#include "OffscreenExporter.h"
#include "Shaders.h"
#include "core/OsvMediaReader.h"
#include "core/SpatialMetadata.h"

#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#else
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#include <QImage>
#include <QPainter>
#include <QFont>

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <chrono>
#include <sstream>
#include <filesystem>
#include <sys/wait.h>

namespace fs = std::filesystem;

namespace a360 {

namespace {

struct HeadlessGL {
#ifdef __APPLE__
    CGLContextObj cglCtx = nullptr;
#else
    EGLDisplay dpy = EGL_NO_DISPLAY;
    EGLContext ctx = EGL_NO_CONTEXT;
    EGLSurface surf = EGL_NO_SURFACE;
#endif
    GLuint prog = 0, vao = 0, fbo = 0, outTex = 0;
    GLuint texY[2]{}, texU[2]{}, texV[2]{};
    int ow = 0, oh = 0;
    int texW = 0, texH = 0;
    int texFmt = -1;

    ~HeadlessGL() { cleanup(); }

    void cleanup() {
#ifdef __APPLE__
        if (cglCtx) {
            CGLSetCurrentContext(nullptr);
            CGLDestroyContext(cglCtx);
            cglCtx = nullptr;
        }
#else
        if (dpy != EGL_NO_DISPLAY) {
            eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
            if (surf != EGL_NO_SURFACE) eglDestroySurface(dpy, surf);
            eglTerminate(dpy);
            dpy = EGL_NO_DISPLAY;
        }
#endif
    }

    GLuint compileShader(GLenum type, const char* src, std::string* err) {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            if (err) *err = std::string("GLSL compile error: ") + log;
            glDeleteShader(s);
            return 0;
        }
        return s;
    }

    bool init(int outW, int outH, std::string* err) {
        ow = outW; oh = outH;
#ifdef __APPLE__
        CGLPixelFormatAttribute attrs[] = {
            kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core,
            kCGLPFAAccelerated,
            kCGLPFAAllowOfflineRenderers,
            (CGLPixelFormatAttribute)0
        };
        CGLPixelFormatObj pix = nullptr;
        GLint npix = 0;
        CGLError ce = CGLChoosePixelFormat(attrs, &pix, &npix);
        if (ce != kCGLNoError || !pix) {
            // Fallback without hardware-only constraint
            CGLPixelFormatAttribute fallbackAttrs[] = {
                kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core,
                (CGLPixelFormatAttribute)0
            };
            ce = CGLChoosePixelFormat(fallbackAttrs, &pix, &npix);
        }
        if (ce != kCGLNoError || !pix) {
            if (err) *err = "Failed to choose macOS CGL OpenGL 3.2+ Core pixel format";
            return false;
        }
        ce = CGLCreateContext(pix, nullptr, &cglCtx);
        CGLDestroyPixelFormat(pix);
        if (ce != kCGLNoError || !cglCtx) {
            if (err) *err = "Failed to create macOS CGL OpenGL context";
            return false;
        }
        if (CGLSetCurrentContext(cglCtx) != kCGLNoError) {
            if (err) *err = "CGLSetCurrentContext failed";
            return false;
        }
#else
        auto eglQueryDevicesEXT = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
        auto eglGetPlatformDisplayEXT = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
        if (eglQueryDevicesEXT && eglGetPlatformDisplayEXT) {
            EGLDeviceEXT devs[8]; EGLint num = 0;
            if (eglQueryDevicesEXT(8, devs, &num) && num > 0) {
                for (int i = 0; i < num; i++) {
                    dpy = eglGetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT, devs[i], nullptr);
                    if (dpy != EGL_NO_DISPLAY && eglInitialize(dpy, nullptr, nullptr)) break;
                    dpy = EGL_NO_DISPLAY;
                }
            }
        }
        if (dpy == EGL_NO_DISPLAY) {
            dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (!eglInitialize(dpy, nullptr, nullptr)) {
                if (err) *err = "Failed to initialize headless EGL";
                return false;
            }
        }
        eglBindAPI(EGL_OPENGL_API);
        EGLint cfgAttr[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
            EGL_NONE
        };
        EGLConfig cfg; EGLint ncfg = 0;
        eglChooseConfig(dpy, cfgAttr, &cfg, 1, &ncfg);
        EGLint ctxAttr[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3,
            EGL_CONTEXT_MINOR_VERSION, 3,
            EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
            EGL_NONE
        };
        ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttr);
        if (ctx == EGL_NO_CONTEXT) {
            if (err) *err = "Failed to create OpenGL 3.3 EGL context";
            return false;
        }
        if (!eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
            EGLint pbAttr[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
            surf = eglCreatePbufferSurface(dpy, cfg, pbAttr);
            if (!eglMakeCurrent(dpy, surf, surf, ctx)) {
                if (err) *err = "eglMakeCurrent failed";
                return false;
            }
        }
#endif

        GLuint vs = compileShader(GL_VERTEX_SHADER, kAvataVertexShader, err);
        GLuint fs = compileShader(GL_FRAGMENT_SHADER, kAvataFragmentShader, err);
        if (!vs || !fs) return false;
        prog = glCreateProgram();
        glAttachShader(prog, vs);
        glAttachShader(prog, fs);
        glLinkProgram(prog);
        glDeleteShader(vs);
        glDeleteShader(fs);

        glGenVertexArrays(1, &vao);
        glGenFramebuffers(1, &fbo);
        glGenTextures(1, &outTex);
        glBindTexture(GL_TEXTURE_2D, outTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, ow, oh, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, outTex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            if (err) *err = "OpenGL FBO incomplete (output resolution may exceed GPU limits)";
            return false;
        }
        return true;
    }

    void ensureInputTextures(int w, int h, int avPixFmt) {
        if (texW == w && texH == h && texFmt == avPixFmt) return;
        for (int i = 0; i < 2; i++) {
            if (texY[i]) glDeleteTextures(1, &texY[i]);
            if (texU[i]) glDeleteTextures(1, &texU[i]);
            if (texV[i]) glDeleteTextures(1, &texV[i]);
            texY[i] = texU[i] = texV[i] = 0;
        }
        texW = w; texH = h; texFmt = avPixFmt;

        bool is16 = (avPixFmt == AV_PIX_FMT_YUV420P10LE || avPixFmt == AV_PIX_FMT_P010LE || avPixFmt == AV_PIX_FMT_P016LE);
        bool semi = (avPixFmt == AV_PIX_FMT_NV12 || avPixFmt == AV_PIX_FMT_P010LE || avPixFmt == AV_PIX_FMT_P016LE);
        GLint yIfmt = is16 ? GL_R16 : GL_R8;
        GLint uvIfmt = semi ? (is16 ? GL_RG16 : GL_RG8) : (is16 ? GL_R16 : GL_R8);
        GLenum uvFmt = semi ? GL_RG : GL_RED;
        GLenum dtype = is16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;

        auto makeTex = [&](GLuint& t, int tw, int th, GLint ifmt, GLenum fmt) {
            glGenTextures(1, &t);
            glBindTexture(GL_TEXTURE_2D, t);
            glTexImage2D(GL_TEXTURE_2D, 0, ifmt, tw, th, 0, fmt, dtype, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        };
        for (int i = 0; i < 2; i++) {
            makeTex(texY[i], w, h, yIfmt, GL_RED);
            makeTex(texU[i], w / 2, h / 2, uvIfmt, uvFmt);
            if (!semi) makeTex(texV[i], w / 2, h / 2, yIfmt, GL_RED);
        }
    }

    void uploadFrame(int slot, const AVFrame* fr) {
        if (!fr) return;
        bool is16 = (fr->format == AV_PIX_FMT_YUV420P10LE || fr->format == AV_PIX_FMT_P010LE || fr->format == AV_PIX_FMT_P016LE);
        bool semi = (fr->format == AV_PIX_FMT_NV12 || fr->format == AV_PIX_FMT_P010LE || fr->format == AV_PIX_FMT_P016LE);
        GLenum dtype = is16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;
        int bppY = is16 ? 2 : 1;

        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        glBindTexture(GL_TEXTURE_2D, texY[slot]);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[0] / bppY);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width, fr->height, GL_RED, dtype, fr->data[0]);

        if (semi) {
            glBindTexture(GL_TEXTURE_2D, texU[slot]);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[1] / (bppY * 2));
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width / 2, fr->height / 2, GL_RG, dtype, fr->data[1]);
        } else {
            glBindTexture(GL_TEXTURE_2D, texU[slot]);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[1] / bppY);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width / 2, fr->height / 2, GL_RED, dtype, fr->data[1]);

            glBindTexture(GL_TEXTURE_2D, texV[slot]);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[2] / bppY);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width / 2, fr->height / 2, GL_RED, dtype, fr->data[2]);
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }

    void setMat3(const char* name, const Mat3& M) {
        float cm[9];
        M.toGlColMajor(cm);
        glUniformMatrix3fv(glGetUniformLocation(prog, name), 1, GL_FALSE, cm);
    }

    void drawFrame(const DecodedFrameSet& frame, const AvataCalibration& calib,
                   ExportMode mode, StabMode stabMode, ProjectionMode projMode,
                   const CameraPose& pose, double manYaw, double manPitch, double manRoll,
                   std::vector<uint8_t>& outRgb) {
        ensureInputTextures(frame.frame0->width, frame.frame0->height, frame.frame0->format);
        uploadFrame(0, frame.frame0);
        if (!frame.sideBySide && frame.frame1) uploadFrame(1, frame.frame1);

        bool is10Lsb = (frame.frame0->format == AV_PIX_FMT_YUV420P10LE);
        bool semi = (frame.frame0->format == AV_PIX_FMT_NV12 ||
                     frame.frame0->format == AV_PIX_FMT_P010LE ||
                     frame.frame0->format == AV_PIX_FMT_P016LE);

        Mat3 Rstab = DjmdParser::computeStabMatrix(frame.imu.qImu, stabMode, manYaw, manPitch, manRoll);
        Mat3 Rview = buildViewRotation(pose.yawDeg, pose.pitchDeg, pose.rollDeg);

        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, ow, oh);
        glUseProgram(prog);

        GLuint texs[6] = {texY[0], texU[0], texV[0], texY[1], texU[1], texV[1]};
        const char* names[6] = {"u_y0","u_u0","u_v0","u_y1","u_u1","u_v1"};
        for (int i = 0; i < 6; i++) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, texs[i]);
            glUniform1i(glGetUniformLocation(prog, names[i]), i);
        }

        const auto& c0 = calib.topLens;
        const auto& c1 = calib.bottomLens;
        glUniform1f(glGetUniformLocation(prog, "u_valScale"), is10Lsb ? 64.0f : 1.0f);
        glUniform1i(glGetUniformLocation(prog, "u_sideBySide"), frame.sideBySide ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog, "u_semiPlanar"), semi ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog, "u_flipY"), 0);

        glUniform4f(glGetUniformLocation(prog, "u_intr0"), c0.fx, c0.fy, c0.cx, c0.cy);
        glUniform4f(glGetUniformLocation(prog, "u_intr1"), c1.fx, c1.fy, c1.cx, c1.cy);
        glUniform1fv(glGetUniformLocation(prog, "u_k0"), 5, c0.k);
        glUniform1fv(glGetUniformLocation(prog, "u_k1"), 5, c1.k);
        glUniform2f(glGetUniformLocation(prog, "u_calibDim"), c0.sensorW, c0.sensorH);
        setMat3("u_R0", calib.R0_cam);
        setMat3("u_R1", calib.R1_cam);
        setMat3("u_Rstab", Rstab);

        glUniform1i(glGetUniformLocation(prog, "u_renderMode"), mode == ExportMode::Panoramic360 ? 0 : 1);
        setMat3("u_Rview", Rview);
        glUniform1f(glGetUniformLocation(prog, "u_fovDeg"), float(pose.fovDeg));
        glUniform1f(glGetUniformLocation(prog, "u_aspect"), float(ow) / float(oh));
        glUniform1i(glGetUniformLocation(prog, "u_projMode"), int(projMode));
        glUniform1f(glGetUniformLocation(prog, "u_blendDeg"), 3.5f);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        outRgb.resize(size_t(ow) * size_t(oh) * 3);
        glReadPixels(0, 0, ow, oh, GL_RGB, GL_UNSIGNED_BYTE, outRgb.data());
    }
};

std::string shellEscape(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string gradeFilterExpr(const std::string& grade) {
    if (grade == "cinematic") {
        // Subtle contrast S-curve + rich saturation + warm highlights / crisp shadows
        return "eq=contrast=1.08:brightness=0.01:saturation=1.18,colorbalance=rs=0.02:gs=0.0:bs=-0.03:rh=0.03:gh=0.01:bh=-0.02,unsharp=5:5:0.45:5:5:0.0";
    }
    if (grade == "vivid") {
        return "eq=contrast=1.10:saturation=1.28,unsharp=5:5:0.5:5:5:0.0";
    }
    if (grade == "warm") {
        return "eq=contrast=1.06:saturation=1.15,colorbalance=rs=0.04:gs=0.01:bs=-0.05:rh=0.05:gh=0.02:bh=-0.04";
    }
    return {};
}

} // namespace

bool OffscreenExporter::renderSnapshot(const SnapshotConfig& cfg,
                                       FrameImuSample* outImu,
                                       std::string* errOut) {
    std::string openPath = cfg.inputPath;
    if (cfg.preferProxyLrf) {
        std::string lrf = OsvMediaReader::findCompanionFile(cfg.inputPath, "LRF");
        if (!lrf.empty()) openPath = lrf;
    }

    OsvMediaReader reader;
    if (!reader.open(openPath, true, errOut)) {
        if (!reader.open(openPath, false, errOut)) return false;
    }

    DecodedFrameSet frame;
    if (!reader.seekTo(cfg.timeSec, frame)) {
        if (errOut) *errOut = "Failed to seek/decode frame at t=" + std::to_string(cfg.timeSec);
        return false;
    }
    if (outImu) *outImu = frame.imu;

    HeadlessGL gl;
    if (!gl.init(cfg.width, cfg.height, errOut)) return false;

    std::vector<uint8_t> rgb;
    gl.drawFrame(frame, reader.info().calib, cfg.mode, cfg.stabMode, cfg.projMode, cfg.pose, 0, 0, 0, rgb);

    QImage img(rgb.data(), cfg.width, cfg.height, cfg.width * 3, QImage::Format_RGB888);
    if (!img.save(QString::fromStdString(cfg.outputImagePath), nullptr, 90)) {
        if (errOut) *errOut = "Failed to save snapshot image: " + cfg.outputImagePath;
        return false;
    }
    return true;
}

bool OffscreenExporter::renderContactSheet(const ContactSheetConfig& cfg,
                                           std::vector<double>* outTimestamps,
                                           std::string* errOut) {
    std::string openPath = cfg.inputPath;
    if (cfg.preferProxyLrf) {
        std::string lrf = OsvMediaReader::findCompanionFile(cfg.inputPath, "LRF");
        if (!lrf.empty()) openPath = lrf;
    }

    OsvMediaReader reader;
    if (!reader.open(openPath, true, errOut)) {
        if (!reader.open(openPath, false, errOut)) return false;
    }

    double dur = reader.info().durationSec;
    double tStart = std::clamp(cfg.startSec, 0.0, std::max(0.0, dur - 0.1));
    double tEnd = (cfg.endSec > tStart) ? std::min(cfg.endSec, dur) : dur;
    int count = std::clamp(cfg.count, 1, 36);
    int cols = std::clamp(cfg.cols, 1, count);
    int rows = (count + cols - 1) / cols;

    HeadlessGL gl;
    if (!gl.init(cfg.tileWidth, cfg.tileHeight, errOut)) return false;

    QImage sheet(cols * cfg.tileWidth, rows * cfg.tileHeight, QImage::Format_RGB888);
    sheet.fill(QColor("#0f172a"));
    QPainter painter(&sheet);
    QFont font("Sans", 13, QFont::Bold);
    painter.setFont(font);

    std::vector<uint8_t> rgb;
    if (outTimestamps) outTimestamps->clear();

    for (int i = 0; i < count; i++) {
        double frac = (count == 1) ? 0.5 : (double(i) + 0.5) / double(count);
        double t = tStart + frac * (tEnd - tStart);
        DecodedFrameSet fr;
        if (!reader.seekTo(t, fr)) continue;
        if (outTimestamps) outTimestamps->push_back(fr.ptsSec);

        gl.drawFrame(fr, reader.info().calib, cfg.mode, cfg.stabMode, cfg.projMode, cfg.pose, 0, 0, 0, rgb);
        QImage tile(rgb.data(), cfg.tileWidth, cfg.tileHeight, cfg.tileWidth * 3, QImage::Format_RGB888);

        int c = i % cols;
        int r = i / cols;
        int ox = c * cfg.tileWidth;
        int oy = r * cfg.tileHeight;
        painter.drawImage(ox, oy, tile);

        // Timestamp + altitude badge
        int mins = int(fr.ptsSec) / 60;
        double rem = fr.ptsSec - mins * 60.0;
        QString label = QString(" #%1  %2:%3 (t=%4s) ")
            .arg(i + 1)
            .arg(mins, 2, 10, QChar('0'))
            .arg(rem, 4, 'f', 1, QChar('0'))
            .arg(fr.ptsSec, 0, 'f', 1);
        if (fr.imu.relAlt > 0.1f) {
            label += QString(" %1m ").arg(fr.imu.relAlt, 0, 'f', 0);
        }
        QFontMetrics fm(font);
        QRect pill(ox + 8, oy + 8, fm.horizontalAdvance(label) + 12, 26);
        painter.fillRect(pill, QColor(15, 23, 42, 210));
        painter.setPen(QColor("#38bdf8"));
        painter.drawText(pill, Qt::AlignCenter, label);

        // Draw yaw guide ticks on 360 contact sheet so agent can read yaw angles directly!
        if (cfg.mode == ExportMode::Panoramic360) {
            QFont sf("Sans", 9, QFont::Bold);
            painter.setFont(sf);
            for (int ydeg : {-135, -90, -45, 0, 45, 90, 135}) {
                int gx = ox + int(((ydeg + 180.0) / 360.0) * cfg.tileWidth);
                painter.setPen(QColor(255, 255, 255, 160));
                painter.drawLine(gx, oy + cfg.tileHeight - 20, gx, oy + cfg.tileHeight);
                painter.fillRect(gx - 18, oy + cfg.tileHeight - 34, 36, 15, QColor(15, 23, 42, 180));
                painter.setPen(QColor("#fbbf24"));
                painter.drawText(gx - 18, oy + cfg.tileHeight - 34, 36, 15, Qt::AlignCenter, QString::number(ydeg));
            }
            painter.setFont(font);
        }
    }
    painter.end();

    if (!sheet.save(QString::fromStdString(cfg.outputImagePath), nullptr, 88)) {
        if (errOut) *errOut = "Failed to save contact sheet: " + cfg.outputImagePath;
        return false;
    }
    return true;
}

bool OffscreenExporter::runExport(const ExportConfig& cfg,
                                  std::atomic<bool>& cancelFlag,
                                  ProgressCb progressCb,
                                  std::string* errOut) {
    auto report = [&](int done, int total, double fps, double eta, const std::string& msg) {
        if (progressCb) progressCb({done, total, fps, eta, msg});
    };

    report(0, 1, 0, 0, "Opening source OSV...");
    OsvMediaReader reader;
    std::string openErr;
    if (!reader.open(cfg.inputOsvPath, cfg.useHwDecode, &openErr)) {
        if (errOut) *errOut = openErr;
        return false;
    }

    const auto& info = reader.info();
    double tStart = std::max(0.0, cfg.trimInSec);
    double tEnd = (cfg.trimOutSec > tStart) ? std::min(cfg.trimOutSec, info.durationSec) : info.durationSec;
    double dur = std::max(0.1, tEnd - tStart);
    double srcFps = (info.fps > 1.0) ? info.fps : 59.94;
    double outFps = (cfg.targetFps > 0 && cfg.targetFps < srcFps - 1.0) ? double(cfg.targetFps) : srcFps;
    int estFrames = std::max(1, int(std::round(dur * outFps)));

    HeadlessGL gl;
    std::string glErr;
    if (!gl.init(cfg.width, cfg.height, &glErr)) {
        if (errOut) *errOut = glErr;
        return false;
    }

    bool needInject = (cfg.mode == ExportMode::Panoramic360 && cfg.injectSpatial360);
    std::string encOutPath = needInject ? (cfg.outputMp4Path + ".tmp_enc.mp4") : cfg.outputMp4Path;

    std::ostringstream cmd;
    cmd << "ffmpeg -y -hide_banner -loglevel error"
        << " -f rawvideo -pix_fmt rgb24 -s " << cfg.width << "x" << cfg.height
        << " -r " << (cfg.targetFps > 0 ? std::to_string(cfg.targetFps) : "60000/1001")
        << " -i pipe:0";

    std::string vf = gradeFilterExpr(cfg.colorGrade);
    if (!vf.empty()) {
        cmd << " -vf " << shellEscape(vf);
    }

#ifdef __APPLE__
    if (cfg.codec == VideoCodecChoice::HevcNvenc10Bit) {
        cmd << " -c:v hevc_videotoolbox -profile:v main10 -allow_sw 1 -b:v " << cfg.bitrateMbps << "M"
            << " -pix_fmt p010le -tag:v hvc1";
    } else if (cfg.codec == VideoCodecChoice::HevcNvenc8Bit) {
        cmd << " -c:v hevc_videotoolbox -allow_sw 1 -b:v " << cfg.bitrateMbps << "M"
            << " -pix_fmt yuv420p -tag:v hvc1";
    } else if (cfg.codec == VideoCodecChoice::H264Nvenc) {
        cmd << " -c:v h264_videotoolbox -allow_sw 1 -b:v " << cfg.bitrateMbps << "M"
            << " -pix_fmt yuv420p";
    } else {
        cmd << " -c:v libx265 -preset medium -crf 19 -pix_fmt yuv420p10le -tag:v hvc1";
    }
#else
    if (cfg.codec == VideoCodecChoice::HevcNvenc10Bit) {
        cmd << " -c:v hevc_nvenc -preset p5 -rc vbr -cq 19 -b:v " << cfg.bitrateMbps << "M"
            << " -maxrate " << int(cfg.bitrateMbps * 1.5) << "M -bufsize " << int(cfg.bitrateMbps * 2) << "M"
            << " -pix_fmt p010le -tag:v hvc1";
    } else if (cfg.codec == VideoCodecChoice::HevcNvenc8Bit) {
        cmd << " -c:v hevc_nvenc -preset p5 -rc vbr -cq 19 -b:v " << cfg.bitrateMbps << "M"
            << " -pix_fmt yuv420p -tag:v hvc1";
    } else if (cfg.codec == VideoCodecChoice::H264Nvenc) {
        cmd << " -c:v h264_nvenc -preset p5 -rc vbr -cq 19 -b:v " << cfg.bitrateMbps << "M"
            << " -pix_fmt yuv420p";
    } else {
        cmd << " -c:v libx265 -preset medium -crf 19 -pix_fmt yuv420p10le -tag:v hvc1";
    }
#endif

    cmd << " -color_primaries bt709 -color_trc bt709 -colorspace bt709"
        << " -movflags +faststart " << shellEscape(encOutPath);

    FILE* ffPipe = popen(cmd.str().c_str(), "w");
    if (!ffPipe) {
        if (errOut) *errOut = "Failed to launch ffmpeg encoder process";
        return false;
    }

    DecodedFrameSet frame;
    bool haveFirst = (tStart > 0.05) ? reader.seekTo(tStart, frame) : reader.readNextFrame(frame);
    if (!haveFirst) {
        pclose(ffPipe);
        if (errOut) *errOut = "Failed to decode first frame at start time";
        return false;
    }

    std::vector<uint8_t> outRgb;
    auto wallStart = std::chrono::steady_clock::now();
    int done = 0;
    double nextEmitTime = tStart;
    const double frameStep = 1.0 / outFps;

    while (!cancelFlag.load()) {
        if (frame.ptsSec > tEnd + 0.001) break;

        if (frame.ptsSec + 0.004 >= nextEmitTime) {
            CameraPose pose = cfg.keyframes.evaluate(frame.ptsSec, cfg.fallbackPose);
            gl.drawFrame(frame, info.calib, cfg.mode, cfg.stabMode, cfg.projMode,
                         pose, cfg.manualYawDeg, cfg.manualPitchDeg, cfg.manualRollDeg, outRgb);

            if (fwrite(outRgb.data(), 1, outRgb.size(), ffPipe) != outRgb.size()) {
                pclose(ffPipe);
                if (errOut) *errOut = "FFmpeg encoder pipe closed unexpectedly";
                return false;
            }
            done++;
            nextEmitTime += frameStep;

            if (done % 5 == 0 || done == 1) {
                double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
                double curFps = done / std::max(0.01, elapsed);
                double eta = std::max(0.0, (estFrames - done) / std::max(0.1, curFps));
                report(done, estFrames, curFps, eta,
                       "Encoding frame " + std::to_string(done) + " / " + std::to_string(estFrames));
            }
        }

        if (!reader.readNextFrame(frame)) break;
    }

    int ffStatus = pclose(ffPipe);
    if (cancelFlag.load()) {
        std::error_code ec;
        fs::remove(encOutPath, ec);
        if (errOut) *errOut = "Export cancelled by user";
        return false;
    }
    if (ffStatus != 0) {
        if (errOut) *errOut = "FFmpeg exited with error code " + std::to_string(WEXITSTATUS(ffStatus));
        return false;
    }

    if (needInject) {
        report(done, done, 0, 0, "Injecting YouTube 360° spherical metadata...");
        std::string injErr;
        bool ok = injectSpherical360Metadata(encOutPath, cfg.outputMp4Path, &injErr);
        std::error_code ec;
        fs::remove(encOutPath, ec);
        if (!ok) {
            if (errOut) *errOut = injErr;
            return false;
        }
    }

    report(done, done, 0, 0, "Done!");
    return true;
}

} // namespace a360
