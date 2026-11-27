#include "LocalApiServer.h"
#include "core/OsvMediaReader.h"
#include "core/KeyframeTrack.h"
#include "core/SpatialMetadata.h"
#include "render/OffscreenExporter.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDateTime>
#include <filesystem>
#include <sstream>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sys/wait.h>

namespace fs = std::filesystem;

namespace a360 {

namespace {

std::string shEsc(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string drawtextEsc(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == ':' || c == '\'' || c == '\\' || c == '%') {
            out += '\\';
        }
        out += c;
    }
    return out;
}

StabMode parseStab(const QString& s) {
    QString l = s.toLower();
    if (l == "follow") return StabMode::HorizonFollowYaw;
    if (l == "raw") return StabMode::RawFpv;
    return StabMode::HorizonWorldLock;
}

ProjectionMode parseProj(const QString& s) {
    QString l = s.toLower();
    if (l == "rect" || l == "rectilinear") return ProjectionMode::Rectilinear;
    if (l == "stereo" || l == "stereographic") return ProjectionMode::Stereographic;
    return ProjectionMode::UltraView;
}

EaseType parseEase(const QJsonValue& v) {
    if (v.isDouble()) return EaseType(v.toInt(0));
    QString l = v.toString("smooth").toLower();
    if (l == "linear") return EaseType::Linear;
    if (l == "hold") return EaseType::Hold;
    return EaseType::Smooth;
}

// Generate procedural broadcast-quality SFX WAV directly via FFmpeg synth filters!
// Types: "whoosh", "riser", "impact", "shimmer"
bool generateProceduralSfx(const std::string& type, const std::string& outWavPath) {
    std::string expr;
    if (type == "whoosh") {
        // Sweeping band-passed stereo pink noise whoosh (0.75s)
        expr = "anoisesrc=color=pink:sample_rate=48000:duration=0.75,"
               "bandpass=f=650:width_type=h:w=900,"
               "afade=t=in:st=0:d=0.30:curve=exp,afade=t=out:st=0.32:d=0.43:curve=exp,"
               "volume=1.8,aformat=channel_layouts=stereo";
    } else if (type == "riser") {
        // Cinematic ascending tension riser (1.8s)
        expr = "aevalsrc='0.35*sin(2*PI*(110+440*t*t/3.24)*t)+0.2*sin(2*PI*(220+880*t*t/3.24)*t)':s=48000:d=1.8,"
               "lowpass=f=2400,afade=t=in:st=0:d=1.55:curve=qsin,afade=t=out:st=1.62:d=0.18,"
               "aformat=channel_layouts=stereo";
    } else if (type == "impact") {
        // Deep cinematic sub-bass boom impact (1.1s)
        expr = "aevalsrc='0.75*sin(2*PI*(95*exp(-3.2*t)+34)*t)*exp(-2.8*t)':s=48000:d=1.1,"
               "lowpass=f=220,afade=t=out:st=0.5:d=0.6,"
               "aformat=channel_layouts=stereo";
    } else {
        // "shimmer" — airy harmonic sparkle for titles/reveals (1.4s)
        expr = "aevalsrc='0.22*sin(2*PI*523.25*t)+0.18*sin(2*PI*659.25*t)+0.16*sin(2*PI*783.99*t)+0.12*sin(2*PI*1046.5*t)':s=48000:d=1.4,"
               "afade=t=in:st=0:d=0.25,afade=t=out:st=0.5:d=0.9:curve=exp,"
               "aformat=channel_layouts=stereo";
    }
    std::string cmd = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i " + shEsc(expr) +
                      " -c:a pcm_s16le " + shEsc(outWavPath);
    return system(cmd.c_str()) == 0;
}

double probeDurationSec(const std::string& path) {
    std::string cmd = "ffprobe -v error -show_entries format=duration -of default=noprint_wrappers=1:nokey=1 " + shEsc(path);
    FILE* f = popen(cmd.c_str(), "r");
    if (!f) return 0.0;
    char buf[128]{};
    if (fgets(buf, sizeof(buf), f) == nullptr) { pclose(f); return 0.0; }
    pclose(f);
    return std::atof(buf);
}

QJsonObject jobToJson(const ApiJob& j) {
    QJsonObject o;
    o["id"] = QString::fromStdString(j.id);
    o["type"] = QString::fromStdString(j.type);
    o["status"] = QString::fromStdString(j.status);
    o["output"] = QString::fromStdString(j.outputPath);
    o["message"] = QString::fromStdString(j.message);
    o["framesDone"] = j.framesDone;
    o["totalFrames"] = j.totalFrames;
    o["percent"] = (j.totalFrames > 0) ? int(std::round(100.0 * j.framesDone / j.totalFrames)) : (j.status == "done" ? 100 : 0);
    o["fps"] = j.fps;
    o["etaSec"] = j.etaSec;
    return o;
}

} // namespace

LocalApiServer::LocalApiServer(QObject* parent) : QObject(parent) {}

LocalApiServer::~LocalApiServer() {
    stop();
}

bool LocalApiServer::start(quint16 port, const QString& host) {
    stop();
    server_ = new QTcpServer(this);
    connect(server_, &QTcpServer::newConnection, this, &LocalApiServer::onNewConnection);
    if (!server_->listen(QHostAddress(host), port)) {
        delete server_;
        server_ = nullptr;
        return false;
    }
    return true;
}

void LocalApiServer::stop() {
    if (server_) {
        server_->close();
        delete server_;
        server_ = nullptr;
    }
    std::lock_guard<std::mutex> lk(jobsMtx_);
    for (auto& kv : jobs_) kv.second->cancel.store(true);
    jobs_.clear();
}

void LocalApiServer::onNewConnection() {
    while (QTcpSocket* sock = server_->nextPendingConnection()) {
        auto buf = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::readyRead, this, [this, sock, buf]() {
            buf->append(sock->readAll());
            int hdrEnd = buf->indexOf("\r\n\r\n");
            if (hdrEnd < 0) return;
            QByteArray hdrs = buf->left(hdrEnd);
            int contentLen = 0;
            for (const QByteArray& line : hdrs.split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    contentLen = line.mid(15).trimmed().toInt();
                }
            }
            if (buf->size() < hdrEnd + 4 + contentLen) return;
            QByteArray req = buf->left(hdrEnd + 4 + contentLen);
            buf->clear();
            handleHttpRequest(sock, req);
        });
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
    }
}

void LocalApiServer::sendJson(QTcpSocket* sock, int statusCode, const QJsonObject& obj) {
    QByteArray body = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const char* reason = (statusCode == 200) ? "OK"
                       : (statusCode == 202) ? "Accepted"
                       : (statusCode == 400) ? "Bad Request"
                       : (statusCode == 404) ? "Not Found" : "Internal Server Error";
    QByteArray resp;
    resp.append(QString("HTTP/1.1 %1 %2\r\n").arg(statusCode).arg(reason).toUtf8());
    resp.append("Content-Type: application/json\r\n");
    resp.append("Access-Control-Allow-Origin: *\r\n");
    resp.append("Connection: close\r\n");
    resp.append(QString("Content-Length: %1\r\n\r\n").arg(body.size()).toUtf8());
    resp.append(body);
    sock->write(resp);
    sock->flush();
    sock->disconnectFromHost();
}

void LocalApiServer::handleHttpRequest(QTcpSocket* sock, const QByteArray& raw) {
    int hdrEnd = raw.indexOf("\r\n\r\n");
    QByteArray hdrBlock = raw.left(hdrEnd);
    QByteArray bodyBytes = raw.mid(hdrEnd + 4);

    QList<QByteArray> lines = hdrBlock.split('\n');
    if (lines.isEmpty()) { sendJson(sock, 400, {{"error", "Malformed HTTP"}}); return; }
    QList<QByteArray> reqParts = lines[0].trimmed().split(' ');
    if (reqParts.size() < 2) { sendJson(sock, 400, {{"error", "Malformed request line"}}); return; }

    QString method = QString::fromUtf8(reqParts[0]).toUpper();
    QString path = QString::fromUtf8(reqParts[1]);
    int qPos = path.indexOf('?');
    if (qPos >= 0) path = path.left(qPos);

    if (method == "OPTIONS") {
        QByteArray resp = "HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: *\r\n"
                          "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
                          "Access-Control-Allow-Headers: Content-Type\r\nConnection: close\r\n\r\n";
        sock->write(resp); sock->flush(); sock->disconnectFromHost();
        return;
    }

    QJsonObject body;
    if (!bodyBytes.trimmed().isEmpty()) {
        auto doc = QJsonDocument::fromJson(bodyBytes);
        if (doc.isObject()) body = doc.object();
    }

    int code = 200;
    QJsonObject res;

    if (method == "GET" && path == "/api/health") {
        res = handleHealth();
    } else if (method == "GET" && (path == "/api/schema" || path == "/")) {
        res = handleSchema();
    } else if (method == "POST" && path == "/api/probe") {
        res = handleProbe(body, code);
    } else if (method == "POST" && path == "/api/snapshot") {
        res = handleSnapshot(body, code);
    } else if (method == "POST" && path == "/api/contact-sheet") {
        res = handleContactSheet(body, code);
    } else if (method == "POST" && path == "/api/project/save") {
        res = handleProjectSave(body, code);
    } else if (method == "POST" && path == "/api/project/load") {
        res = handleProjectLoad(body, code);
    } else if (method == "POST" && path == "/api/render") {
        res = handleRender(body, code);
    } else if (method == "POST" && path == "/api/compose") {
        res = handleCompose(body, code);
    } else if (method == "GET" && path == "/api/jobs") {
        res = handleJobsList();
    } else if (method == "GET" && path.startsWith("/api/jobs/")) {
        res = handleJobGet(path.mid(10).toStdString(), code);
    } else if (method == "DELETE" && path.startsWith("/api/jobs/")) {
        res = handleJobDelete(path.mid(10).toStdString(), code);
    } else {
        code = 404;
        res = {{"error", "Unknown endpoint: " + method + " " + path}};
    }

    sendJson(sock, code, res);
}

QJsonObject LocalApiServer::handleHealth() {
    return {
        {"status", "ok"},
        {"service", "Avata360 Studio Local API"},
        {"version", "1.2.0"},
#ifdef __APPLE__
        {"platform", "macos-apple-silicon"},
        {"encoder", "videotoolbox"},
#else
        {"platform", "linux"},
        {"encoder", "nvenc"},
#endif
        {"port", int(port())}
    };
}

QJsonObject LocalApiServer::handleSchema() {
    QJsonObject eps;
    eps["GET /api/health"] = "Check server health and port";
    eps["POST /api/probe"] = "Inspect .OSV/.LRF metadata, duration, fps, calibration, and companion files. Body: {input}";
    eps["POST /api/snapshot"] = "Render a single GPU preview JPEG at any timestamp in 360 or reframe (80-180 deg FOV). Body: {input, output, time, mode:'360'|'reframe', width, height, yaw, pitch, roll, fov, proj:'ultraview'|'rect'|'stereo', stab:'world'|'follow'|'raw', useProxy:true}";
    eps["POST /api/contact-sheet"] = "Render a timestamped grid across a flight with yaw ticks for fast scouting. Body: {input, output, count, cols, tileWidth, tileHeight, mode, start, end}";
    eps["POST /api/project/save"] = "Save marked Camera View keyframes to a .avata360.json file. Body: {path, trimIn, trimOut, stabMode, projMode, keyframes:[{time,yaw,pitch,roll,fov,ease,label}]}";
    eps["POST /api/project/load"] = "Load a .avata360.json file. Body: {path}";
    eps["POST /api/render"] = "Start async RTX GPU render job (360 YouTube 4K/5.7K/8K MP4 OR Normal 4K/1080p keyframed MP4). Body: {input, output, mode:'360'|'reframe', res:'8k'|'5.7k'|'4k'|'1080p', aspect:'16:9'|'9:16', codec:'hevc10'|'hevc8'|'h264'|'x265', fps:60|30, bitrateMbps, start, end, stab, proj, grade:''|'cinematic'|'vivid'|'warm', yaw, pitch, roll, fov, keyframes:[...], viewsJson}";
    eps["POST /api/compose"] = "Start async multi-clip final edit job with xfade transitions, background music, procedural/file SFX (whoosh/riser/impact/shimmer), color grade, and branded title cards. Body: {output, clips:[{path, transition, transitionDur}], bgm:{path, startSec, volume, fadeIn, fadeOut}, sfx:[{type:'whoosh'|'riser'|'impact'|'shimmer', path, atSec, volume}], titles:[{text, subtitle, start, duration, color, accent}], grade, codec, bitrateMbps}";
    eps["GET /api/jobs"] = "List all render/compose jobs";
    eps["GET /api/jobs/{id}"] = "Get job status, progress %, fps, etaSec, output";
    eps["DELETE /api/jobs/{id}"] = "Cancel a running job";
    return {{"service", "Avata360 Studio Local API"}, {"version", "1.1.0"}, {"endpoints", eps}};
}

QJsonObject LocalApiServer::handleProbe(const QJsonObject& body, int& code) {
    std::string input = body["input"].toString().toStdString();
    if (input.empty()) { code = 400; return {{"error", "Missing 'input' path"}}; }

    OsvMediaReader reader;
    std::string err;
    if (!reader.open(input, false, &err)) {
        code = 400;
        return {{"error", QString::fromStdString(err)}};
    }
    const auto& info = reader.info();
    QJsonObject calib;
    calib["deviceModel"] = QString::fromStdString(info.calib.deviceModel);
    calib["firmware"] = QString::fromStdString(info.calib.firmwareVersion);
    calib["topFx"] = info.calib.topLens.fx;
    calib["bottomFx"] = info.calib.bottomLens.fx;
    calib["valid"] = info.calib.valid;

    return {
        {"path", QString::fromStdString(info.path)},
        {"companionLrf", QString::fromStdString(info.companionLrfPath)},
        {"companionOsv", QString::fromStdString(info.companionOsvPath)},
        {"isSideBySideLrf", info.isSideBySideLrf},
        {"width", info.width},
        {"height", info.height},
        {"fps", info.fps},
        {"durationSec", info.durationSec},
        {"totalFrames", qint64(info.totalFrames)},
        {"is10Bit", info.is10Bit},
        {"codec", QString::fromStdString(info.codecName)},
        {"calibration", calib}
    };
}

QJsonObject LocalApiServer::handleSnapshot(const QJsonObject& body, int& code) {
    SnapshotConfig cfg;
    cfg.inputPath = body["input"].toString().toStdString();
    cfg.outputImagePath = body["output"].toString().toStdString();
    if (cfg.inputPath.empty() || cfg.outputImagePath.empty()) {
        code = 400; return {{"error", "Missing 'input' or 'output'"}};
    }
    cfg.timeSec = body["time"].toDouble(0.0);
    QString mode = body["mode"].toString("reframe").toLower();
    cfg.mode = (mode == "360" || mode == "equirect") ? ExportMode::Panoramic360 : ExportMode::NormalReframe;
    cfg.width = body["width"].toInt(cfg.mode == ExportMode::Panoramic360 ? 1280 : 1280);
    cfg.height = body["height"].toInt(cfg.mode == ExportMode::Panoramic360 ? 640 : 720);
    cfg.stabMode = parseStab(body["stab"].toString("world"));
    cfg.projMode = parseProj(body["proj"].toString("ultraview"));
    cfg.pose.yawDeg = body["yaw"].toDouble(0.0);
    cfg.pose.pitchDeg = body["pitch"].toDouble(0.0);
    cfg.pose.rollDeg = body["roll"].toDouble(0.0);
    cfg.pose.fovDeg = std::clamp(body["fov"].toDouble(105.0), 80.0, 180.0);
    cfg.preferProxyLrf = body["useProxy"].toBool(true);

    FrameImuSample imu;
    std::string err;
    if (!OffscreenExporter::renderSnapshot(cfg, &imu, &err)) {
        code = 500; return {{"error", QString::fromStdString(err)}};
    }
    return {
        {"ok", true},
        {"output", QString::fromStdString(cfg.outputImagePath)},
        {"timeSec", imu.ptsSec},
        {"width", cfg.width},
        {"height", cfg.height},
        {"lat", imu.lat},
        {"lon", imu.lon},
        {"relAlt", imu.relAlt}
    };
}

QJsonObject LocalApiServer::handleContactSheet(const QJsonObject& body, int& code) {
    ContactSheetConfig cfg;
    cfg.inputPath = body["input"].toString().toStdString();
    cfg.outputImagePath = body["output"].toString().toStdString();
    if (cfg.inputPath.empty() || cfg.outputImagePath.empty()) {
        code = 400; return {{"error", "Missing 'input' or 'output'"}};
    }
    cfg.count = body["count"].toInt(9);
    cfg.cols = body["cols"].toInt(3);
    QString mode = body["mode"].toString("360").toLower();
    cfg.mode = (mode == "reframe" || mode == "normal") ? ExportMode::NormalReframe : ExportMode::Panoramic360;
    cfg.tileWidth = body["tileWidth"].toInt(640);
    cfg.tileHeight = body["tileHeight"].toInt(cfg.mode == ExportMode::Panoramic360 ? 320 : 360);
    cfg.stabMode = parseStab(body["stab"].toString("world"));
    cfg.projMode = parseProj(body["proj"].toString("ultraview"));
    cfg.pose.yawDeg = body["yaw"].toDouble(0.0);
    cfg.pose.pitchDeg = body["pitch"].toDouble(0.0);
    cfg.pose.fovDeg = std::clamp(body["fov"].toDouble(110.0), 80.0, 180.0);
    cfg.startSec = body["start"].toDouble(0.0);
    cfg.endSec = body["end"].toDouble(-1.0);
    cfg.preferProxyLrf = body["useProxy"].toBool(true);

    std::vector<double> ts;
    std::string err;
    if (!OffscreenExporter::renderContactSheet(cfg, &ts, &err)) {
        code = 500; return {{"error", QString::fromStdString(err)}};
    }
    QJsonArray arr;
    for (double t : ts) arr.append(t);
    return {
        {"ok", true},
        {"output", QString::fromStdString(cfg.outputImagePath)},
        {"timestamps", arr}
    };
}

QJsonObject LocalApiServer::handleProjectSave(const QJsonObject& body, int& code) {
    std::string path = body["path"].toString().toStdString();
    if (path.empty()) { code = 400; return {{"error", "Missing 'path'"}}; }
    KeyframeTrack track;
    for (const auto& v : body["keyframes"].toArray()) {
        QJsonObject o = v.toObject();
        CameraKeyframe k;
        k.timeSec = o["time"].toDouble();
        k.yawDeg = o["yaw"].toDouble();
        k.pitchDeg = o["pitch"].toDouble();
        k.rollDeg = o["roll"].toDouble();
        k.fovDeg = std::clamp(o["fov"].toDouble(100.0), 80.0, 180.0);
        k.ease = parseEase(o["ease"]);
        k.label = o["label"].toString().toStdString();
        track.addOrUpdate(k);
    }
    bool ok = track.saveJson(path, body["trimIn"].toDouble(0.0), body["trimOut"].toDouble(0.0),
                             int(parseStab(body["stab"].toString("world"))),
                             int(parseProj(body["proj"].toString("ultraview"))));
    if (!ok) { code = 500; return {{"error", "Failed to save project JSON"}}; }
    return {{"ok", true}, {"path", QString::fromStdString(path)}, {"keyframes", track.count()}};
}

QJsonObject LocalApiServer::handleProjectLoad(const QJsonObject& body, int& code) {
    std::string path = body["path"].toString().toStdString();
    if (path.empty()) { code = 400; return {{"error", "Missing 'path'"}}; }
    KeyframeTrack track;
    double ti = 0, to = 0; int sm = 0, pm = 0;
    if (!track.loadJson(path, ti, to, sm, pm)) {
        code = 404; return {{"error", "Failed to load project JSON"}};
    }
    QJsonArray arr;
    for (const auto& k : track.keyframes()) {
        arr.append(QJsonObject{
            {"time", k.timeSec}, {"yaw", k.yawDeg}, {"pitch", k.pitchDeg},
            {"roll", k.rollDeg}, {"fov", k.fovDeg}, {"ease", int(k.ease)},
            {"label", QString::fromStdString(k.label)}
        });
    }
    return {{"ok", true}, {"trimIn", ti}, {"trimOut", to}, {"stabMode", sm}, {"projMode", pm}, {"keyframes", arr}};
}

QJsonObject LocalApiServer::handleRender(const QJsonObject& body, int& code) {
    ExportConfig cfg;
    cfg.inputOsvPath = body["input"].toString().toStdString();
    cfg.outputMp4Path = body["output"].toString().toStdString();
    if (cfg.inputOsvPath.empty() || cfg.outputMp4Path.empty()) {
        code = 400; return {{"error", "Missing 'input' or 'output'"}};
    }

    QString mode = body["mode"].toString("360").toLower();
    cfg.mode = (mode == "reframe" || mode == "normal") ? ExportMode::NormalReframe : ExportMode::Panoramic360;

    QString res = body["res"].toString("4k").toLower();
    QString aspect = body["aspect"].toString("16:9");
    bool customBitrate = body.contains("bitrateMbps");

    if (cfg.mode == ExportMode::Panoramic360) {
        if (res == "8k") { cfg.width = 7680; cfg.height = 3840; cfg.bitrateMbps = 180; }
        else if (res == "5.7k") { cfg.width = 5760; cfg.height = 2880; cfg.bitrateMbps = 120; }
        else { cfg.width = 3840; cfg.height = 1920; cfg.bitrateMbps = 80; }
        cfg.injectSpatial360 = body["injectSpatial360"].toBool(true);
    } else {
        bool vert = (aspect == "9:16");
        if (res == "1080p" || res == "1080") {
            cfg.width = vert ? 1080 : 1920;
            cfg.height = vert ? 1920 : 1080;
            cfg.bitrateMbps = 28;
        } else {
            cfg.width = vert ? 2160 : 3840;
            cfg.height = vert ? 3840 : 2160;
            cfg.bitrateMbps = 65;
        }
        cfg.injectSpatial360 = false;
    }
    if (body.contains("width")) cfg.width = body["width"].toInt(cfg.width);
    if (body.contains("height")) cfg.height = body["height"].toInt(cfg.height);
    if (customBitrate) cfg.bitrateMbps = body["bitrateMbps"].toInt(cfg.bitrateMbps);

    QString codec = body["codec"].toString("hevc10").toLower();
    if (codec == "hevc8") cfg.codec = VideoCodecChoice::HevcNvenc8Bit;
    else if (codec == "h264") cfg.codec = VideoCodecChoice::H264Nvenc;
    else if (codec == "x265") cfg.codec = VideoCodecChoice::SoftwareX265;
    else cfg.codec = VideoCodecChoice::HevcNvenc10Bit;
    if (cfg.width > 4096 && cfg.codec == VideoCodecChoice::H264Nvenc) cfg.codec = VideoCodecChoice::HevcNvenc10Bit;

    int fps = body["fps"].toInt(0);
    cfg.targetFps = (fps == 30) ? 30 : 0;
    cfg.trimInSec = body["start"].toDouble(0.0);
    cfg.trimOutSec = body["end"].toDouble(-1.0);
    cfg.stabMode = parseStab(body["stab"].toString("world"));
    cfg.projMode = parseProj(body["proj"].toString("ultraview"));
    cfg.useHwDecode = body["useHwDecode"].toBool(true);
    cfg.colorGrade = body["grade"].toString("").toStdString();

    cfg.fallbackPose.yawDeg = body["yaw"].toDouble(0.0);
    cfg.fallbackPose.pitchDeg = body["pitch"].toDouble(0.0);
    cfg.fallbackPose.rollDeg = body["roll"].toDouble(0.0);
    cfg.fallbackPose.fovDeg = std::clamp(body["fov"].toDouble(105.0), 80.0, 180.0);

    if (body.contains("viewsJson")) {
        double ti = cfg.trimInSec, to = cfg.trimOutSec;
        int sm = int(cfg.stabMode), pm = int(cfg.projMode);
        cfg.keyframes.loadJson(body["viewsJson"].toString().toStdString(), ti, to, sm, pm);
    }
    if (body.contains("keyframes")) {
        for (const auto& v : body["keyframes"].toArray()) {
            QJsonObject o = v.toObject();
            CameraKeyframe k;
            k.timeSec = o["time"].toDouble();
            k.yawDeg = o["yaw"].toDouble();
            k.pitchDeg = o["pitch"].toDouble();
            k.rollDeg = o["roll"].toDouble();
            k.fovDeg = std::clamp(o["fov"].toDouble(100.0), 80.0, 180.0);
            k.ease = parseEase(o["ease"]);
            k.label = o["label"].toString().toStdString();
            cfg.keyframes.addOrUpdate(k);
        }
    }

    auto job = std::make_shared<ApiJob>();
    job->id = "job_" + std::to_string(nextJobId_.fetch_add(1));
    job->type = "render";
    job->status = "running";
    job->outputPath = cfg.outputMp4Path;
    job->message = "Queued on GPU...";

    {
        std::lock_guard<std::mutex> lk(jobsMtx_);
        jobs_[job->id] = job;
    }

    job->worker = std::thread([this, job, cfg]() {
        std::string err;
        bool ok = OffscreenExporter::runExport(
            cfg, job->cancel,
            [this, job](const ExportProgress& p) {
                std::lock_guard<std::mutex> lk(jobsMtx_);
                job->framesDone = p.framesDone;
                job->totalFrames = p.totalFrames;
                job->fps = p.fps;
                job->etaSec = p.etaSec;
                job->message = p.statusText;
            },
            &err);
        std::lock_guard<std::mutex> lk(jobsMtx_);
        if (ok) {
            job->status = "done";
            job->message = "Completed";
        } else {
            job->status = job->cancel.load() ? "cancelled" : "error";
            job->message = err;
        }
    });

    code = 202;
    return jobToJson(*job);
}

QJsonObject LocalApiServer::handleCompose(const QJsonObject& body, int& code) {
    std::string outPath = body["output"].toString().toStdString();
    QJsonArray clipsArr = body["clips"].toArray();
    if (outPath.empty() || clipsArr.isEmpty()) {
        code = 400; return {{"error", "Missing 'output' or non-empty 'clips' array"}};
    }

    auto job = std::make_shared<ApiJob>();
    job->id = "job_" + std::to_string(nextJobId_.fetch_add(1));
    job->type = "compose";
    job->status = "running";
    job->outputPath = outPath;
    job->message = "Composing clips, audio, SFX, and brand overlays...";

    {
        std::lock_guard<std::mutex> lk(jobsMtx_);
        jobs_[job->id] = job;
    }

    QJsonObject reqCopy = body;
    job->worker = std::thread([this, job, reqCopy, outPath]() {
        auto fail = [&](const std::string& msg) {
            std::lock_guard<std::mutex> lk(jobsMtx_);
            job->status = "error";
            job->message = msg;
        };

        QJsonArray clipsArr = reqCopy["clips"].toArray();
        struct ClipItem { std::string path; std::string trans; double transDur; double dur; };
        std::vector<ClipItem> clips;
        for (const auto& v : clipsArr) {
            QJsonObject o = v.toObject();
            ClipItem c;
            c.path = o["path"].toString().toStdString();
            c.trans = o["transition"].toString("fade").toStdString();
            // In FFmpeg xfade, "dissolve" is a grainy random-pixel dither; "fade" is a smooth cross-dissolve!
            if (c.trans == "dissolve" || c.trans == "crossfade") c.trans = "fade";
            else if (c.trans == "pixeldissolve") c.trans = "dissolve";
            c.transDur = std::clamp(o["transitionDur"].toDouble(0.8), 0.1, 2.5);
            c.dur = probeDurationSec(c.path);
            if (c.dur <= 0.1) { fail("Invalid or unreadable clip: " + c.path); return; }
            clips.push_back(c);
        }

        // Build FFmpeg inputs: videos first, then BGM, then SFX files
        std::vector<std::string> inputs;
        for (const auto& c : clips) inputs.push_back(c.path);

        int bgmIdx = -1;
        double bgmStart = 0.0, bgmVol = 0.85, bgmFadeIn = 1.5, bgmFadeOut = 2.5;
        if (reqCopy.contains("bgm") && reqCopy["bgm"].isObject()) {
            QJsonObject b = reqCopy["bgm"].toObject();
            std::string bp = b["path"].toString().toStdString();
            if (!bp.empty() && fs::exists(bp)) {
                bgmIdx = int(inputs.size());
                inputs.push_back(bp);
                bgmStart = b["startSec"].toDouble(0.0);
                bgmVol = b["volume"].toDouble(0.85);
                bgmFadeIn = b["fadeIn"].toDouble(1.5);
                bgmFadeOut = b["fadeOut"].toDouble(2.5);
            }
        }

        struct SfxItem { int inputIdx; double atSec; double vol; std::string tempPath; };
        std::vector<SfxItem> sfxs;
        std::vector<std::string> tempFiles;
        int sfxCounter = 0;
        for (const auto& v : reqCopy["sfx"].toArray()) {
            QJsonObject o = v.toObject();
            std::string p = o["path"].toString().toStdString();
            std::string type = o["type"].toString().toStdString();
            std::string tmp;
            if (p.empty() && !type.empty()) {
                tmp = "/tmp/avata360_sfx_" + job->id + "_" + std::to_string(sfxCounter++) + ".wav";
                if (generateProceduralSfx(type, tmp)) {
                    p = tmp;
                    tempFiles.push_back(tmp);
                }
            }
            if (!p.empty() && fs::exists(p)) {
                SfxItem si;
                si.inputIdx = int(inputs.size());
                si.atSec = std::max(0.0, o["atSec"].toDouble(0.0));
                si.vol = o["volume"].toDouble(0.75);
                si.tempPath = tmp;
                inputs.push_back(p);
                sfxs.push_back(si);
            }
        }

        // Build filter_complex for video chain
        std::ostringstream fc;
        double totalDur = clips[0].dur;
        std::string curV = "[0:v]";

        if (clips.size() > 1) {
            // Normalize timebase/SAR/fps for xfade stability
            for (size_t i = 0; i < clips.size(); i++) {
                fc << "[" << i << ":v]settb=AVTB,fps=60000/1001,format=yuv420p[vn" << i << "];";
            }
            curV = "[vn0]";
            double offset = clips[0].dur;
            for (size_t i = 1; i < clips.size(); i++) {
                double td = std::min(clips[i - 1].transDur, std::min(clips[i - 1].dur, clips[i].dur) * 0.4);
                offset = std::max(0.1, offset - td);
                std::string nextV = "[vx" + std::to_string(i) + "]";
                fc << curV << "[vn" << i << "]xfade=transition=" << clips[i - 1].trans
                   << ":duration=" << td << ":offset=" << offset << nextV << ";";
                curV = nextV;
                offset += clips[i].dur;
            }
            totalDur = offset;
        } else {
            fc << "[0:v]format=yuv420p[vn0];";
            curV = "[vn0]";
        }

        // Color grade + subtle vignette + fade in/out
        std::string grade = reqCopy["grade"].toString("cinematic").toStdString();
        std::ostringstream vfx;
        if (grade == "cinematic") {
            vfx << "eq=contrast=1.08:brightness=0.01:saturation=1.18,"
                << "colorbalance=rs=0.02:gs=0.0:bs=-0.03:rh=0.03:gh=0.01:bh=-0.02,"
                << "vignette=angle=PI/6:eval=init,";
        } else if (grade == "vivid") {
            vfx << "eq=contrast=1.10:saturation=1.28,vignette=angle=PI/7:eval=init,";
        } else if (grade == "teal_orange") {
            vfx << "eq=contrast=1.10:saturation=1.20,"
                << "colorbalance=rs=-0.04:gs=0.01:bs=0.06:rh=0.06:gh=0.02:bh=-0.05,"
                << "vignette=angle=PI/6:eval=init,";
        }

        // Branded title & lower-third text overlays
        QJsonArray titlesArr = reqCopy["titles"].toArray();
        auto pickFont = [](std::initializer_list<const char*> cands) -> std::string {
            for (const char* p : cands) {
                if (fs::exists(p)) return p;
            }
            return "";
        };
        std::string fontBold = pickFont({
            "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf"
        });
        std::string fontReg = pickFont({
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf"
        });
        if (fontReg.empty()) fontReg = fontBold;

        for (const auto& tv : titlesArr) {
            QJsonObject to = tv.toObject();
            std::string txt = drawtextEsc(to["text"].toString().toStdString());
            std::string sub = drawtextEsc(to["subtitle"].toString().toStdString());
            double st = to["start"].toDouble(0.8);
            double du = to["duration"].toDouble(4.0);
            double en = st + du;
            std::string pos = to["position"].toString("center").toStdString();
            std::string accent = to["accent"].toString("0x38bdf8").toStdString();

            // Smooth fade alpha expression
            std::ostringstream alpha;
            alpha << "if(lt(t," << st << "),0,if(lt(t," << (st + 0.5) << "),(t-" << st << ")/0.5,"
                  << "if(lt(t," << (en - 0.6) << "),1,if(lt(t," << en << "),(" << en << "-t)/0.6,0))))";

            if (pos == "lower_left") {
                // Branded lower-third bar + accent line
                vfx << "drawbox=x=iw*0.05:y=ih*0.80:w=iw*0.004:h=ih*0.095:color=" << accent
                    << "@0.95:t=fill:enable='between(t," << st << "," << en << ")',";
                vfx << "drawtext=fontfile=" << fontBold << ":text='" << txt
                    << "':fontcolor=white:fontsize=h*0.042:x=w*0.065:y=h*0.805"
                    << ":shadowcolor=black@0.75:shadowx=2:shadowy=2:alpha='" << alpha.str() << "',";
                if (!sub.empty()) {
                    vfx << "drawtext=fontfile=" << fontReg << ":text='" << sub
                        << "':fontcolor=0xe2e8f0:fontsize=h*0.024:x=w*0.065:y=h*0.860"
                        << ":shadowcolor=black@0.75:shadowx=2:shadowy=2:alpha='" << alpha.str() << "',";
                }
            } else {
                // Hero title card (centered with subtle brand accent bar)
                vfx << "drawtext=fontfile=" << fontBold << ":text='" << txt
                    << "':fontcolor=white:fontsize=h*0.068:x=(w-text_w)/2:y=(h-text_h)/2-h*0.03"
                    << ":shadowcolor=black@0.8:shadowx=3:shadowy=3:alpha='" << alpha.str() << "',";
                if (!sub.empty()) {
                    vfx << "drawtext=fontfile=" << fontReg << ":text='" << sub
                        << "':fontcolor=" << accent << ":fontsize=h*0.028:x=(w-text_w)/2:y=(h/2)+h*0.045"
                        << ":shadowcolor=black@0.8:shadowx=2:shadowy=2:alpha='" << alpha.str() << "',";
                }
            }
        }

        double fadeOutSt = std::max(0.1, totalDur - 1.2);
        vfx << "fade=t=in:st=0:d=0.8,fade=t=out:st=" << fadeOutSt << ":d=1.2";

        fc << curV << vfx.str() << "[vout]";

        // Audio graph (BGM + SFX)
        bool hasAudio = (bgmIdx >= 0 || !sfxs.empty());
        if (hasAudio) {
            fc << ";";
            std::vector<std::string> mixTags;
            if (bgmIdx >= 0) {
                double afOutSt = std::max(0.1, totalDur - bgmFadeOut);
                fc << "[" << bgmIdx << ":a]atrim=start=" << bgmStart << ":duration=" << totalDur
                   << ",asetpts=PTS-STARTPTS,volume=" << bgmVol
                   << ",afade=t=in:st=0:d=" << bgmFadeIn
                   << ",afade=t=out:st=" << afOutSt << ":d=" << bgmFadeOut
                   << ",aformat=sample_rates=48000:channel_layouts=stereo[abgm];";
                mixTags.push_back("[abgm]");
            }
            for (size_t i = 0; i < sfxs.size(); i++) {
                int delayMs = int(std::round(sfxs[i].atSec * 1000.0));
                std::string tag = "[asfx" + std::to_string(i) + "]";
                fc << "[" << sfxs[i].inputIdx << ":a]volume=" << sfxs[i].vol
                   << ",adelay=" << delayMs << "|" << delayMs
                   << ",aformat=sample_rates=48000:channel_layouts=stereo" << tag << ";";
                mixTags.push_back(tag);
            }
            if (mixTags.size() == 1) {
                fc << mixTags[0] << "alimiter=limit=0.95[aout]";
            } else {
                for (const auto& t : mixTags) fc << t;
                fc << "amix=inputs=" << mixTags.size()
                   << ":duration=first:dropout_transition=0:normalize=0,alimiter=limit=0.95[aout]";
            }
        }

        // Build final FFmpeg command
        bool is360 = reqCopy["injectSpatial360"].toBool(false);
        std::string encOut = is360 ? (outPath + ".tmp_comp.mp4") : outPath;
        QString codec = reqCopy["codec"].toString("h264").toLower();
        int br = reqCopy["bitrateMbps"].toInt(45);

        std::ostringstream cmd;
        cmd << "ffmpeg -y -hide_banner -loglevel error";
        for (const auto& inp : inputs) cmd << " -i " << shEsc(inp);
        cmd << " -filter_complex " << shEsc(fc.str()) << " -map '[vout]'";
        if (hasAudio) cmd << " -map '[aout]' -c:a aac -b:a 320k -ar 48000";

#ifdef __APPLE__
        if (codec == "hevc10") {
            cmd << " -c:v hevc_videotoolbox -profile:v main10 -allow_sw 1 -b:v " << br << "M -pix_fmt p010le -tag:v hvc1";
        } else if (codec == "hevc8") {
            cmd << " -c:v hevc_videotoolbox -allow_sw 1 -b:v " << br << "M -pix_fmt yuv420p -tag:v hvc1";
        } else {
            cmd << " -c:v h264_videotoolbox -allow_sw 1 -b:v " << br << "M -pix_fmt yuv420p";
        }
#else
        if (codec == "hevc10") {
            cmd << " -c:v hevc_nvenc -preset p5 -rc vbr -cq 19 -b:v " << br << "M -pix_fmt p010le -tag:v hvc1";
        } else if (codec == "hevc8") {
            cmd << " -c:v hevc_nvenc -preset p5 -rc vbr -cq 19 -b:v " << br << "M -pix_fmt yuv420p -tag:v hvc1";
        } else {
            cmd << " -c:v h264_nvenc -preset p5 -rc vbr -cq 19 -b:v " << br << "M -pix_fmt yuv420p";
        }
#endif
        cmd << " -color_primaries bt709 -color_trc bt709 -colorspace bt709 -movflags +faststart "
            << shEsc(encOut) << " 2>&1";

        FILE* pipe = popen(cmd.str().c_str(), "r");
        std::string ffOut;
        if (pipe) {
            char buf[512];
            while (fgets(buf, sizeof(buf), pipe)) ffOut += buf;
        }
        int st = pipe ? pclose(pipe) : -1;

        for (const auto& tf : tempFiles) {
            std::error_code ec;
            fs::remove(tf, ec);
        }

        if (st != 0) {
            fail("Compose ffmpeg failed: " + ffOut.substr(0, 400));
            return;
        }

        if (is360) {
            std::string injErr;
            bool ok = injectSpherical360Metadata(encOut, outPath, &injErr);
            std::error_code ec;
            fs::remove(encOut, ec);
            if (!ok) { fail(injErr); return; }
        }

        std::lock_guard<std::mutex> lk(jobsMtx_);
        job->status = "done";
        job->framesDone = 100;
        job->totalFrames = 100;
        job->message = "Composed successfully (" + std::to_string(int(std::round(totalDur))) + "s)";
    });

    code = 202;
    return jobToJson(*job);
}

QJsonObject LocalApiServer::handleJobsList() {
    std::lock_guard<std::mutex> lk(jobsMtx_);
    QJsonArray arr;
    for (const auto& kv : jobs_) arr.append(jobToJson(*kv.second));
    return {{"jobs", arr}};
}

QJsonObject LocalApiServer::handleJobGet(const std::string& id, int& code) {
    std::lock_guard<std::mutex> lk(jobsMtx_);
    auto it = jobs_.find(id);
    if (it == jobs_.end()) { code = 404; return {{"error", "Job not found"}}; }
    return jobToJson(*it->second);
}

QJsonObject LocalApiServer::handleJobDelete(const std::string& id, int& code) {
    std::lock_guard<std::mutex> lk(jobsMtx_);
    auto it = jobs_.find(id);
    if (it == jobs_.end()) { code = 404; return {{"error", "Job not found"}}; }
    it->second->cancel.store(true);
    return {{"ok", true}, {"id", QString::fromStdString(id)}, {"status", "cancelling"}};
}

} // namespace a360
