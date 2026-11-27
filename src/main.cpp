#include <QApplication>
#include <QGuiApplication>
#include <QSurfaceFormat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <atomic>
#include "ui/MainWindow.h"
#include "api/LocalApiServer.h"
#include "render/OffscreenExporter.h"

namespace {

void printUsage(const char* argv0) {
    fprintf(stderr,
        "Avata360 Studio v1.1 — Native Linux DJI Avata 360 Viewer, Local Agent API & GPU Exporter\n\n"
        "GUI Mode (also starts Local API on 127.0.0.1:8765):\n"
        "  %s [file.OSV]\n\n"
        "Headless Local API Server Mode (for coding agents & automation):\n"
        "  %s --serve [--port 8765] [--host 127.0.0.1]\n"
        "  Endpoints: GET /api/health, GET /api/schema, POST /api/probe, POST /api/snapshot,\n"
        "             POST /api/contact-sheet, POST /api/project/save, POST /api/project/load,\n"
        "             POST /api/render, POST /api/compose, GET /api/jobs, GET /api/jobs/{id}\n\n"
        "CLI Export Mode:\n"
        "  %s --cli --input <file.OSV> --output <out.mp4> [options]\n"
        "    --mode 360|reframe        Export 360 panoramic (default) or normal reframed video\n"
        "    --res 8k|5.7k|4k|1080p    Output resolution (default: 4k)\n"
        "    --aspect 16:9|9:16        Aspect ratio for reframe mode (default: 16:9)\n"
        "    --codec hevc10|hevc8|h264|x265  Encoder (default: hevc10)\n"
        "    --fps 60|30               Target framerate (default: source 59.94)\n"
        "    --bitrate <Mbps>          Target bitrate in Mbps (default: auto)\n"
        "    --start <sec>             Trim start time in seconds\n"
        "    --end <sec>               Trim end time in seconds\n"
        "    --stab world|follow|raw   Stabilization mode (default: world)\n"
        "    --proj ultraview|rect|stereo  Reframe projection (default: ultraview)\n"
        "    --grade cinematic|vivid|warm  Color grade look\n"
        "    --views <file.json>       Load Camera Views keyframe JSON\n"
        "    --yaw <deg> --pitch <deg> --fov <80..180>  Static reframe angle\n"
        "    --no-hwdec                Disable NVDEC hardware decode\n",
        argv0, argv0, argv0);
}

int runServe(int argc, char** argv) {
    quint16 port = 8765;
    QString host = "127.0.0.1";
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--port" && i + 1 < argc) port = quint16(std::atoi(argv[++i]));
        else if (a == "--host" && i + 1 < argc) host = QString::fromUtf8(argv[++i]);
    }
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY") && !getenv("QT_QPA_PLATFORM")) {
        setenv("QT_QPA_PLATFORM", "offscreen", 1);
    }
    QGuiApplication app(argc, argv);
    a360::LocalApiServer server;
    if (!server.start(port, host)) {
        fprintf(stderr, "Failed to start Local API Server on %s:%u\n", host.toUtf8().constData(), port);
        return 1;
    }
    fprintf(stdout, "Avata360 Studio Local API listening on http://%s:%u\n", host.toUtf8().constData(), server.port());
    fprintf(stdout, "Schema: http://%s:%u/api/schema\n", host.toUtf8().constData(), server.port());
    fflush(stdout);
    return app.exec();
}

int runCli(int argc, char** argv) {
    a360::ExportConfig cfg;
    std::string res = "4k";
    std::string aspect = "16:9";
    std::string viewsJson;
    bool customBitrate = false;

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--cli") continue;
        else if (a == "--help" || a == "-h") { printUsage(argv[0]); return 0; }
        else if (a == "--input" || a == "-i") cfg.inputOsvPath = next();
        else if (a == "--output" || a == "-o") cfg.outputMp4Path = next();
        else if (a == "--mode") {
            std::string m = next();
            cfg.mode = (m == "reframe" || m == "normal") ? a360::ExportMode::NormalReframe : a360::ExportMode::Panoramic360;
        } else if (a == "--res") res = next();
        else if (a == "--aspect") aspect = next();
        else if (a == "--codec") {
            std::string c = next();
            if (c == "hevc8") cfg.codec = a360::VideoCodecChoice::HevcNvenc8Bit;
            else if (c == "h264") cfg.codec = a360::VideoCodecChoice::H264Nvenc;
            else if (c == "x265") cfg.codec = a360::VideoCodecChoice::SoftwareX265;
            else cfg.codec = a360::VideoCodecChoice::HevcNvenc10Bit;
        } else if (a == "--fps") {
            int f = std::atoi(next().c_str());
            cfg.targetFps = (f == 30) ? 30 : 0;
        } else if (a == "--bitrate") { cfg.bitrateMbps = std::atoi(next().c_str()); customBitrate = true; }
        else if (a == "--start") cfg.trimInSec = std::atof(next().c_str());
        else if (a == "--end") cfg.trimOutSec = std::atof(next().c_str());
        else if (a == "--stab") {
            std::string s = next();
            if (s == "follow") cfg.stabMode = a360::StabMode::HorizonFollowYaw;
            else if (s == "raw") cfg.stabMode = a360::StabMode::RawFpv;
            else cfg.stabMode = a360::StabMode::HorizonWorldLock;
        } else if (a == "--proj") {
            std::string p = next();
            if (p == "rect") cfg.projMode = a360::ProjectionMode::Rectilinear;
            else if (p == "stereo") cfg.projMode = a360::ProjectionMode::Stereographic;
            else cfg.projMode = a360::ProjectionMode::UltraView;
        } else if (a == "--grade") cfg.colorGrade = next();
        else if (a == "--views") viewsJson = next();
        else if (a == "--yaw") cfg.fallbackPose.yawDeg = std::atof(next().c_str());
        else if (a == "--pitch") cfg.fallbackPose.pitchDeg = std::atof(next().c_str());
        else if (a == "--roll") cfg.fallbackPose.rollDeg = std::atof(next().c_str());
        else if (a == "--fov") cfg.fallbackPose.fovDeg = std::clamp(std::atof(next().c_str()), 80.0, 180.0);
        else if (a == "--no-hwdec") cfg.useHwDecode = false;
    }

    if (cfg.inputOsvPath.empty() || cfg.outputMp4Path.empty()) {
        printUsage(argv[0]);
        return 1;
    }

    if (cfg.mode == a360::ExportMode::Panoramic360) {
        if (res == "8k" || res == "8K") { cfg.width = 7680; cfg.height = 3840; if (!customBitrate) cfg.bitrateMbps = 180; }
        else if (res == "5.7k" || res == "5.7K") { cfg.width = 5760; cfg.height = 2880; if (!customBitrate) cfg.bitrateMbps = 120; }
        else { cfg.width = 3840; cfg.height = 1920; if (!customBitrate) cfg.bitrateMbps = 80; }
        cfg.injectSpatial360 = true;
    } else {
        bool vert = (aspect == "9:16");
        if (res == "1080p" || res == "1080") {
            cfg.width = vert ? 1080 : 1920;
            cfg.height = vert ? 1920 : 1080;
            if (!customBitrate) cfg.bitrateMbps = 28;
        } else {
            cfg.width = vert ? 2160 : 3840;
            cfg.height = vert ? 3840 : 2160;
            if (!customBitrate) cfg.bitrateMbps = 65;
        }
        cfg.injectSpatial360 = false;
    }

    if (!viewsJson.empty()) {
        double ti = cfg.trimInSec, to = cfg.trimOutSec;
        int sm = int(cfg.stabMode), pm = int(cfg.projMode);
        if (!cfg.keyframes.loadJson(viewsJson, ti, to, sm, pm)) {
            fprintf(stderr, "Warning: failed to load views JSON %s\n", viewsJson.c_str());
        }
    }

    std::atomic<bool> cancel{false};
    std::string err;
    bool ok = a360::OffscreenExporter::runExport(
        cfg, cancel,
        [](const a360::ExportProgress& p) {
            fprintf(stderr, "\r[%3d%%] %s (%.1f fps, ETA %.0fs)   ",
                    p.totalFrames > 0 ? int(100.0 * p.framesDone / p.totalFrames) : 0,
                    p.statusText.c_str(), p.fps, p.etaSec);
            fflush(stderr);
        },
        &err);
    fprintf(stderr, "\n");
    if (!ok) {
        fprintf(stderr, "Export failed: %s\n", err.c_str());
        return 1;
    }
    fprintf(stderr, "Exported: %s\n", cfg.outputMp4Path.c_str());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--serve") == 0) return runServe(argc, argv);
        if (std::strcmp(argv[i], "--cli") == 0 || std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            return runCli(argc, argv);
        }
    }

    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setApplicationName("Avata360 Studio");
    app.setOrganizationName("Avata360Linux");

    a360::MainWindow win;
    win.show();

    if (argc >= 2 && argv[1][0] != '-') {
        win.openMediaFile(QString::fromLocal8Bit(argv[1]));
    }

    return app.exec();
}
