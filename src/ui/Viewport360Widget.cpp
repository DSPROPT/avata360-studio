#include "Viewport360Widget.h"
#include "render/Shaders.h"
#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <cmath>
#include <algorithm>

namespace a360 {

Viewport360Widget::Viewport360Widget(QWidget* parent)
    : QOpenGLWidget(parent) {
    setAcceptDrops(true);
    setMinimumSize(480, 270);
    setCursor(Qt::OpenHandCursor);
}

Viewport360Widget::~Viewport360Widget() {
    makeCurrent();
    for (int i = 0; i < 2; i++) {
        if (texY_[i]) glDeleteTextures(1, &texY_[i]);
        if (texU_[i]) glDeleteTextures(1, &texU_[i]);
        if (texV_[i]) glDeleteTextures(1, &texV_[i]);
    }
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (prog_) glDeleteProgram(prog_);
    doneCurrent();
}

void Viewport360Widget::initializeGL() {
    initializeOpenGLFunctions();
    glClearColor(0.06f, 0.07f, 0.09f, 1.0f);

    auto compile = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            qWarning("Viewport shader error: %s", log);
        }
        return s;
    };

    GLuint vs = compile(GL_VERTEX_SHADER, kAvataVertexShader);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kAvataFragmentShader);
    prog_ = glCreateProgram();
    glAttachShader(prog_, vs);
    glAttachShader(prog_, fs);
    glLinkProgram(prog_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glGenVertexArrays(1, &vao_);
    glReady_ = true;
}

void Viewport360Widget::resizeGL(int w, int h) {
    Q_UNUSED(w);
    Q_UNUSED(h);
}

void Viewport360Widget::ensureTextures(int w, int h, int avPixFmt) {
    if (texW_ == w && texH_ == h && texFmt_ == avPixFmt) return;
    for (int i = 0; i < 2; i++) {
        if (texY_[i]) glDeleteTextures(1, &texY_[i]);
        if (texU_[i]) glDeleteTextures(1, &texU_[i]);
        if (texV_[i]) glDeleteTextures(1, &texV_[i]);
        texY_[i] = texU_[i] = texV_[i] = 0;
    }
    texW_ = w; texH_ = h; texFmt_ = avPixFmt;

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
        makeTex(texY_[i], w, h, yIfmt, GL_RED);
        makeTex(texU_[i], w / 2, h / 2, uvIfmt, uvFmt);
        if (!semi) makeTex(texV_[i], w / 2, h / 2, yIfmt, GL_RED);
    }
}

void Viewport360Widget::uploadPlaneSet(int slot, const AVFrame* fr) {
    if (!fr) return;
    bool is16 = (fr->format == AV_PIX_FMT_YUV420P10LE || fr->format == AV_PIX_FMT_P010LE || fr->format == AV_PIX_FMT_P016LE);
    bool semi = (fr->format == AV_PIX_FMT_NV12 || fr->format == AV_PIX_FMT_P010LE || fr->format == AV_PIX_FMT_P016LE);
    GLenum dtype = is16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;
    int bppY = is16 ? 2 : 1;

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glBindTexture(GL_TEXTURE_2D, texY_[slot]);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[0] / bppY);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width, fr->height, GL_RED, dtype, fr->data[0]);

    if (semi) {
        glBindTexture(GL_TEXTURE_2D, texU_[slot]);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[1] / (bppY * 2));
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width / 2, fr->height / 2, GL_RG, dtype, fr->data[1]);
    } else {
        glBindTexture(GL_TEXTURE_2D, texU_[slot]);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[1] / bppY);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width / 2, fr->height / 2, GL_RED, dtype, fr->data[1]);

        glBindTexture(GL_TEXTURE_2D, texV_[slot]);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, fr->linesize[2] / bppY);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fr->width / 2, fr->height / 2, GL_RED, dtype, fr->data[2]);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void Viewport360Widget::setCalibration(const AvataCalibration& calib) {
    calib_ = calib;
    update();
}

void Viewport360Widget::uploadDecodedFrame(const DecodedFrameSet& frame) {
    if (!frame.valid || !frame.frame0) return;
    if (!glReady_) return;
    makeCurrent();
    ensureTextures(frame.frame0->width, frame.frame0->height, frame.frame0->format);
    uploadPlaneSet(0, frame.frame0);
    if (!frame.sideBySide && frame.frame1) {
        uploadPlaneSet(1, frame.frame1);
    }
    sideBySide_ = frame.sideBySide;
    is10Lsb_ = (frame.frame0->format == AV_PIX_FMT_YUV420P10LE);
    semiPlanar_ = (frame.frame0->format == AV_PIX_FMT_NV12 ||
                   frame.frame0->format == AV_PIX_FMT_P010LE ||
                   frame.frame0->format == AV_PIX_FMT_P016LE);
    curImu_ = frame.imu;
    hasFrame_ = true;
    doneCurrent();
    update();
}

void Viewport360Widget::clearFrame() {
    hasFrame_ = false;
    update();
}

void Viewport360Widget::setViewportMode(ViewportMode mode) {
    viewMode_ = mode;
    setCursor(mode == ViewportMode::EquirectMap ? Qt::ArrowCursor : Qt::OpenHandCursor);
    update();
}

void Viewport360Widget::setStabMode(StabMode mode) { stabMode_ = mode; update(); }
void Viewport360Widget::setProjectionMode(ProjectionMode mode) { projMode_ = mode; update(); }
void Viewport360Widget::setPreviewAspect(double aspect) { previewAspect_ = aspect; update(); }
void Viewport360Widget::setPose(const CameraPose& pose) { pose_ = pose; update(); }
void Viewport360Widget::setHudBadge(const QString& badge) { hudBadge_ = badge; update(); }
void Viewport360Widget::setManualHorizonOffset(double y, double p, double r) {
    manYaw_ = y; manPitch_ = p; manRoll_ = r; update();
}

void Viewport360Widget::setMat3Uniform(const char* name, const Mat3& M) {
    float cm[9];
    M.toGlColMajor(cm);
    glUniformMatrix3fv(glGetUniformLocation(prog_, name), 1, GL_FALSE, cm);
}

void Viewport360Widget::paintGL() {
    glClear(GL_COLOR_BUFFER_BIT);

    const qreal dpr = devicePixelRatioF();
    const int fbW = int(std::round(width() * dpr));
    const int fbH = int(std::round(height() * dpr));

    // Compute active letterboxed sub-viewport for Equirect (2:1) or Reframe aspect (16:9 / 9:16)
    double targetAspect = (viewMode_ == ViewportMode::EquirectMap) ? 2.0 : previewAspect_;
    double widgetAspect = double(std::max(1, width())) / double(std::max(1, height()));

    int vpX = 0, vpY = 0, vpW = fbW, vpH = fbH;
    QRect cropRectLogical(0, 0, width(), height());
    if (viewMode_ == ViewportMode::EquirectMap || viewMode_ == ViewportMode::DirectorPreview) {
        if (widgetAspect > targetAspect) {
            vpW = int(std::round(fbH * targetAspect));
            vpX = (fbW - vpW) / 2;
            int lw = int(std::round(height() * targetAspect));
            cropRectLogical = QRect((width() - lw) / 2, 0, lw, height());
        } else {
            vpH = int(std::round(fbW / targetAspect));
            vpY = (fbH - vpH) / 2;
            int lh = int(std::round(width() / targetAspect));
            cropRectLogical = QRect(0, (height() - lh) / 2, width(), lh);
        }
    }

    if (hasFrame_ && prog_) {
        glViewport(vpX, vpY, std::max(1, vpW), std::max(1, vpH));
        glUseProgram(prog_);

        GLuint texs[6] = {texY_[0], texU_[0], texV_[0], texY_[1], texU_[1], texV_[1]};
        const char* names[6] = {"u_y0","u_u0","u_v0","u_y1","u_u1","u_v1"};
        for (int i = 0; i < 6; i++) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, texs[i]);
            glUniform1i(glGetUniformLocation(prog_, names[i]), i);
        }

        const auto& c0 = calib_.topLens;
        const auto& c1 = calib_.bottomLens;
        Mat3 Rstab = DjmdParser::computeStabMatrix(curImu_.qImu, stabMode_, manYaw_, manPitch_, manRoll_);
        Mat3 Rview = buildViewRotation(pose_.yawDeg, pose_.pitchDeg, pose_.rollDeg);

        glUniform1f(glGetUniformLocation(prog_, "u_valScale"), is10Lsb_ ? 64.0f : 1.0f);
        glUniform1i(glGetUniformLocation(prog_, "u_sideBySide"), sideBySide_ ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog_, "u_semiPlanar"), semiPlanar_ ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog_, "u_flipY"), 1);

        glUniform4f(glGetUniformLocation(prog_, "u_intr0"), c0.fx, c0.fy, c0.cx, c0.cy);
        glUniform4f(glGetUniformLocation(prog_, "u_intr1"), c1.fx, c1.fy, c1.cx, c1.cy);
        glUniform1fv(glGetUniformLocation(prog_, "u_k0"), 5, c0.k);
        glUniform1fv(glGetUniformLocation(prog_, "u_k1"), 5, c1.k);
        glUniform2f(glGetUniformLocation(prog_, "u_calibDim"), c0.sensorW, c0.sensorH);
        setMat3Uniform("u_R0", calib_.R0_cam);
        setMat3Uniform("u_R1", calib_.R1_cam);
        setMat3Uniform("u_Rstab", Rstab);

        glUniform1i(glGetUniformLocation(prog_, "u_renderMode"),
                    viewMode_ == ViewportMode::EquirectMap ? 0 : 1);
        setMat3Uniform("u_Rview", Rview);
        glUniform1f(glGetUniformLocation(prog_, "u_fovDeg"), float(pose_.fovDeg));
        glUniform1f(glGetUniformLocation(prog_, "u_aspect"), float(vpW) / float(std::max(1, vpH)));
        glUniform1i(glGetUniformLocation(prog_, "u_projMode"), int(projMode_));
        glUniform1f(glGetUniformLocation(prog_, "u_blendDeg"), 3.5f);

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glUseProgram(0);
    }

    // Draw HUD overlay using QPainter
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (!hasFrame_) {
        p.setPen(QColor("#64748b"));
        QFont f = font();
        f.setPointSize(16);
        f.setBold(true);
        p.setFont(f);
        p.drawText(rect().adjusted(0, -18, 0, -18), Qt::AlignCenter,
                   "Drop a DJI Avata 360 .OSV (or .LRF) file here");
        f.setPointSize(11);
        f.setBold(false);
        p.setFont(f);
        p.setPen(QColor("#94a3b8"));
        p.drawText(rect().adjusted(0, 22, 0, 22), Qt::AlignCenter,
                   "Click Open .OSV above  •  Drag to look 360°  •  Scroll for 80°–180° FOV  •  Press K to mark view");
        return;
    }

    // Framing border when in Director Preview or Equirect mode
    if (viewMode_ == ViewportMode::DirectorPreview) {
        p.setPen(QPen(QColor(56, 189, 248, 170), 1.5));
        p.drawRect(cropRectLogical.adjusted(1, 1, -1, -1));
        // Subtle rule-of-thirds crosshair
        p.setPen(QPen(QColor(255, 255, 255, 40), 1.0, Qt::DashLine));
        int x1 = cropRectLogical.left() + cropRectLogical.width() / 3;
        int x2 = cropRectLogical.left() + (cropRectLogical.width() * 2) / 3;
        int y1 = cropRectLogical.top() + cropRectLogical.height() / 3;
        int y2 = cropRectLogical.top() + (cropRectLogical.height() * 2) / 3;
        p.drawLine(x1, cropRectLogical.top(), x1, cropRectLogical.bottom());
        p.drawLine(x2, cropRectLogical.top(), x2, cropRectLogical.bottom());
        p.drawLine(cropRectLogical.left(), y1, cropRectLogical.right(), y1);
        p.drawLine(cropRectLogical.left(), y2, cropRectLogical.right(), y2);
    }

    // Top-left HUD pill
    QString modeStr = (viewMode_ == ViewportMode::FreeLook360) ? "360° FREE LOOK"
                    : (viewMode_ == ViewportMode::DirectorPreview) ? "DIRECTOR KEYFRAME VIEW"
                    : "EQUIRECTANGULAR 360°";
    QString infoText = QString("%1   |   YAW %2°  PITCH %3°  ROLL %4°  FOV %5°")
        .arg(modeStr)
        .arg(pose_.yawDeg, 0, 'f', 1)
        .arg(pose_.pitchDeg, 0, 'f', 1)
        .arg(pose_.rollDeg, 0, 'f', 1)
        .arg(pose_.fovDeg, 0, 'f', 0);

    QFont hf = font();
    hf.setPointSize(9);
    hf.setBold(true);
    p.setFont(hf);
    QFontMetrics fm(hf);
    QRect pill(12, 12, fm.horizontalAdvance(infoText) + 22, 26);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(15, 23, 42, 195));
    p.drawRoundedRect(pill, 6, 6);
    p.setPen(QColor("#e2e8f0"));
    p.drawText(pill, Qt::AlignCenter, infoText);

    // Top-right stream quality badge
    if (!hudBadge_.isEmpty()) {
        QRect bRect(width() - fm.horizontalAdvance(hudBadge_) - 34, 12,
                    fm.horizontalAdvance(hudBadge_) + 22, 26);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(14, 165, 233, 210));
        p.drawRoundedRect(bRect, 6, 6);
        p.setPen(QColor("#0f172a"));
        p.drawText(bRect, Qt::AlignCenter, hudBadge_);
    }
}

void Viewport360Widget::mousePressEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton && viewMode_ != ViewportMode::EquirectMap) {
        dragging_ = true;
        lastMouse_ = ev->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void Viewport360Widget::mouseMoveEvent(QMouseEvent* ev) {
    if (!dragging_) return;
    QPoint d = ev->pos() - lastMouse_;
    lastMouse_ = ev->pos();
    // Scale drag sensitivity smoothly with FOV
    double sens = (pose_.fovDeg / std::max(200.0, double(width()))) * 1.1;
    pose_.yawDeg = wrapAngleDeg(pose_.yawDeg - d.x() * sens);
    pose_.pitchDeg = std::clamp(pose_.pitchDeg + d.y() * sens, -89.5, 89.5);
    update();
    emit poseChangedByUser(pose_);
}

void Viewport360Widget::mouseReleaseEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton && dragging_) {
        dragging_ = false;
        setCursor(Qt::OpenHandCursor);
    }
}

void Viewport360Widget::mouseDoubleClickEvent(QMouseEvent* ev) {
    Q_UNUSED(ev);
    if (viewMode_ != ViewportMode::EquirectMap) {
        pose_.yawDeg = 0.0;
        pose_.pitchDeg = 0.0;
        pose_.rollDeg = 0.0;
        pose_.fovDeg = 100.0;
        update();
        emit poseChangedByUser(pose_);
    }
}

void Viewport360Widget::wheelEvent(QWheelEvent* ev) {
    if (viewMode_ == ViewportMode::EquirectMap) return;
    double delta = ev->angleDelta().y() / 120.0;
    pose_.fovDeg = std::clamp(pose_.fovDeg - delta * 5.0, 80.0, 180.0);
    update();
    emit poseChangedByUser(pose_);
}

void Viewport360Widget::dragEnterEvent(QDragEnterEvent* ev) {
    if (ev->mimeData()->hasUrls()) ev->acceptProposedAction();
}

void Viewport360Widget::dropEvent(QDropEvent* ev) {
    const auto urls = ev->mimeData()->urls();
    if (!urls.isEmpty()) {
        emit fileDropped(urls.first().toLocalFile());
    }
}

} // namespace a360
