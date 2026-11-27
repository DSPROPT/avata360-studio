#include "TimelineWidget.h"
#include <QPainter>
#include <QMouseEvent>
#include <QMenu>
#include <QPolygon>
#include <cmath>
#include <algorithm>

namespace a360 {

namespace {
QString fmtTime(double sec) {
    int total = std::max(0, int(std::floor(sec)));
    int m = total / 60;
    int s = total % 60;
    return QString("%1:%2").arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
}
} // namespace

TimelineWidget::TimelineWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(74);
    setMaximumHeight(88);
    setMouseTracking(true);
}

void TimelineWidget::setDuration(double sec) {
    durationSec_ = std::max(0.0, sec);
    trimIn_ = 0.0;
    trimOut_ = durationSec_;
    currentSec_ = 0.0;
    update();
}

void TimelineWidget::setCurrentTime(double sec) {
    currentSec_ = std::clamp(sec, 0.0, std::max(0.0, durationSec_));
    update();
}

void TimelineWidget::setTrimRange(double inSec, double outSec) {
    trimIn_ = std::clamp(inSec, 0.0, durationSec_);
    trimOut_ = std::clamp(outSec, trimIn_, durationSec_);
    update();
}

void TimelineWidget::setKeyframes(const KeyframeTrack* track) {
    track_ = track;
    update();
}

void TimelineWidget::setSelectedKeyframe(int idx) {
    selectedKf_ = idx;
    update();
}

int TimelineWidget::timeToX(double sec) const {
    int usable = std::max(1, width() - 2 * kPadX);
    if (durationSec_ <= 1e-6) return kPadX;
    double u = std::clamp(sec / durationSec_, 0.0, 1.0);
    return kPadX + int(std::round(u * usable));
}

double TimelineWidget::xToTime(int x) const {
    int usable = std::max(1, width() - 2 * kPadX);
    double u = std::clamp(double(x - kPadX) / double(usable), 0.0, 1.0);
    return u * durationSec_;
}

int TimelineWidget::hitTestKeyframe(const QPoint& pt) const {
    if (!track_) return -1;
    int kfY = 50;
    for (int i = 0; i < track_->count(); i++) {
        int kx = timeToX(track_->at(i).timeSec);
        if (std::abs(pt.x() - kx) <= 9 && std::abs(pt.y() - kfY) <= 11) {
            return i;
        }
    }
    return -1;
}

void TimelineWidget::paintEvent(QPaintEvent* ev) {
    Q_UNUSED(ev);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Background
    p.fillRect(rect(), QColor("#0f172a"));
    p.setPen(QColor("#1e293b"));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    const int trackY = 30;
    const int trackH = 12;
    const int x0 = kPadX;
    const int x1 = width() - kPadX;

    // Ruler ticks
    if (durationSec_ > 0.1) {
        double step = 5.0;
        if (durationSec_ > 300) step = 30.0;
        else if (durationSec_ > 120) step = 15.0;
        else if (durationSec_ > 40) step = 10.0;
        else if (durationSec_ < 15) step = 2.0;

        QFont f = font();
        f.setPointSize(8);
        p.setFont(f);
        for (double t = 0.0; t <= durationSec_ + 0.001; t += step) {
            int tx = timeToX(t);
            p.setPen(QColor("#334155"));
            p.drawLine(tx, 16, tx, 24);
            p.setPen(QColor("#64748b"));
            p.drawText(tx - 16, 2, 36, 14, Qt::AlignCenter, fmtTime(t));
        }
    }

    // Track base bar
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#1e293b"));
    p.drawRoundedRect(x0, trackY, x1 - x0, trackH, 4, 4);

    // Active trim region
    if (durationSec_ > 0.0) {
        int ix = timeToX(trimIn_);
        int ox = timeToX(trimOut_);
        p.setBrush(QColor(14, 165, 233, 110));
        p.drawRoundedRect(ix, trackY, std::max(2, ox - ix), trackH, 4, 4);

        // Trim In / Out handles
        p.setBrush(QColor("#22d3ee"));
        p.drawRoundedRect(ix - 3, trackY - 3, 6, trackH + 6, 2, 2);
        p.drawRoundedRect(ox - 3, trackY - 3, 6, trackH + 6, 2, 2);
    }

    // Keyframe lane line
    const int kfY = 54;
    p.setPen(QColor("#1e293b"));
    p.drawLine(x0, kfY, x1, kfY);

    // Draw Camera View keyframe diamonds + connecting interpolation bar
    if (track_ && track_->count() > 0 && durationSec_ > 0.0) {
        if (track_->count() >= 2) {
            int fx = timeToX(track_->at(0).timeSec);
            int lx = timeToX(track_->at(track_->count() - 1).timeSec);
            p.setPen(QPen(QColor("#f59e0b"), 2.0));
            p.drawLine(fx, kfY, lx, kfY);
        }
        for (int i = 0; i < track_->count(); i++) {
            int kx = timeToX(track_->at(i).timeSec);
            bool sel = (i == selectedKf_);
            int r = sel ? 8 : 6;
            QPolygon dia;
            dia << QPoint(kx, kfY - r) << QPoint(kx + r, kfY)
                << QPoint(kx, kfY + r) << QPoint(kx - r, kfY);
            p.setPen(QPen(sel ? QColor("#ffffff") : QColor("#0f172a"), 1.5));
            p.setBrush(sel ? QColor("#fbbf24") : QColor("#f59e0b"));
            p.drawPolygon(dia);
        }
    }

    // Playhead
    if (durationSec_ > 0.0) {
        int px = timeToX(currentSec_);
        p.setPen(QPen(QColor("#38bdf8"), 2.0));
        p.drawLine(px, 16, px, height() - 4);
        QPolygon head;
        head << QPoint(px - 6, 14) << QPoint(px + 6, 14) << QPoint(px, 23);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#38bdf8"));
        p.drawPolygon(head);
    }
}

void TimelineWidget::mousePressEvent(QMouseEvent* ev) {
    if (durationSec_ <= 0.0) return;

    if (ev->button() == Qt::RightButton) {
        int hit = hitTestKeyframe(ev->pos());
        if (hit >= 0) {
            QMenu menu(this);
            QAction* delAct = menu.addAction("Delete Marked View");
            if (menu.exec(ev->globalPosition().toPoint()) == delAct) {
                emit keyframeDeleteRequested(hit);
            }
        }
        return;
    }

    if (ev->button() != Qt::LeftButton) return;

    int kfHit = hitTestKeyframe(ev->pos());
    if (kfHit >= 0) {
        dragTarget_ = DragTarget::Keyframe;
        dragKfIdx_ = kfHit;
        selectedKf_ = kfHit;
        emit keyframeSelected(kfHit);
        emit seekRequested(track_->at(kfHit).timeSec);
        update();
        return;
    }

    int ix = timeToX(trimIn_);
    int ox = timeToX(trimOut_);
    if (ev->pos().y() >= 22 && ev->pos().y() <= 46) {
        if (std::abs(ev->pos().x() - ix) <= 8) {
            dragTarget_ = DragTarget::TrimIn;
            return;
        }
        if (std::abs(ev->pos().x() - ox) <= 8) {
            dragTarget_ = DragTarget::TrimOut;
            return;
        }
    }

    dragTarget_ = DragTarget::Playhead;
    double t = xToTime(ev->pos().x());
    currentSec_ = t;
    update();
    emit seekRequested(t);
}

void TimelineWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (durationSec_ <= 0.0) return;
    double t = xToTime(ev->pos().x());

    if (dragTarget_ == DragTarget::Playhead) {
        currentSec_ = t;
        update();
        emit seekRequested(t);
    } else if (dragTarget_ == DragTarget::TrimIn) {
        trimIn_ = std::min(t, trimOut_ - 0.5);
        update();
        emit trimChanged(trimIn_, trimOut_);
    } else if (dragTarget_ == DragTarget::TrimOut) {
        trimOut_ = std::max(t, trimIn_ + 0.5);
        update();
        emit trimChanged(trimIn_, trimOut_);
    } else if (dragTarget_ == DragTarget::Keyframe && dragKfIdx_ >= 0) {
        emit keyframeMoved(dragKfIdx_, t);
        update();
    } else {
        // Hover cursor feedback
        if (hitTestKeyframe(ev->pos()) >= 0) setCursor(Qt::PointingHandCursor);
        else setCursor(Qt::ArrowCursor);
    }
}

void TimelineWidget::mouseReleaseEvent(QMouseEvent* ev) {
    Q_UNUSED(ev);
    dragTarget_ = DragTarget::None;
    dragKfIdx_ = -1;
}

} // namespace a360
