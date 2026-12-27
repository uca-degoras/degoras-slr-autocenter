#include "OverlayCanvasWidget.h"

// C++ INCLUDES
#include <array>
#include <cmath>

// QT INCLUDES
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

namespace
{
constexpr double kPi = 3.14159265358979323846;

QString formatOptArcsec(const std::optional<double>& value)
{
    if (!value.has_value() || !std::isfinite(*value)) {
        return QStringLiteral("N/D");
    }
    return QStringLiteral("%1\"").arg(*value, 0, 'f', 2);
}
} // namespace

OverlayCanvasWidget::OverlayCanvasWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(640, 440);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void OverlayCanvasWidget::setFrameOutput(
    const QImage& image,
    const degoras::result::FrameResult& result,
    const QSize& sourceFrameSize)
{
    if (!image.isNull()) {
        m_frameImage = image;
        m_sourceFrameSize = sourceFrameSize.isValid() ? sourceFrameSize : image.size();
    } else if (sourceFrameSize.isValid()) {
        m_sourceFrameSize = sourceFrameSize;
    }
    m_result = result;

    // Acumula la trayectoria amarilla únicamente con detecciones frescas (solo coordenadas, sin copiar imagen).
    if (result.mode != degoras::tracking::Mode::Beam &&
        result.vector.has_value() &&
        result.vector->freshness == degoras::tracking::Freshness::Fresh &&
        std::isfinite(result.vector->centroid_x_px) &&
        std::isfinite(result.vector->centroid_y_px)) {
        const std::uint64_t srcIdx = result.vector->source_frame_index;
        if (!m_lastTrajectoryFrame.has_value() || *m_lastTrajectoryFrame != srcIdx) {
            if (m_lastTrajectoryFrame.has_value() && srcIdx < *m_lastTrajectoryFrame) {
                m_trajectory.clear();
            }
            m_lastTrajectoryFrame = srcIdx;
            if (m_trajectory.size() >= kMaxTrajectoryPoints) {
                m_trajectory.removeFirst();
            }
            m_trajectory.append(QPointF(result.vector->centroid_x_px, result.vector->centroid_y_px));
        }
    }

    update();
}

void OverlayCanvasWidget::setOverlayGeometry(const degoras::gui::SessionOverlayGeometry& geometry)
{
    m_geometry = geometry;
    update();
}

void OverlayCanvasWidget::clearTrajectory()
{
    m_trajectory.clear();
    m_lastTrajectoryFrame.reset();
    update();
}

void OverlayCanvasWidget::setManualClickEnabled(bool enabled)
{
    m_manualClickEnabled = enabled;
    setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
}

void OverlayCanvasWidget::mousePressEvent(QMouseEvent* event)
{
    if (m_manualClickEnabled && event->button() == Qt::LeftButton) {
        const QRectF targetRect = computeTargetImageRect();
        if (targetRect.contains(event->position())) {
            const QPointF imgPt = widgetToImage(event->position(), targetRect);
            m_manualClickEnabled = false;
            setCursor(Qt::ArrowCursor);
            emit manualReferencePicked(imgPt);
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

QRectF OverlayCanvasWidget::computeTargetImageRect() const
{
    if (m_frameImage.isNull() || width() <= 0 || height() <= 0) {
        return {};
    }
    const QSizeF imgSize = m_frameImage.size();
    const double scale = qMin(width() / imgSize.width(), height() / imgSize.height());
    const double w = imgSize.width() * scale;
    const double h = imgSize.height() * scale;
    const double x = (width() - w) * 0.5;
    const double y = (height() - h) * 0.5;
    return QRectF(x, y, w, h);
}

QPointF OverlayCanvasWidget::imageToWidget(const QPointF& imgPt, const QRectF& targetRect) const
{
    const QSize refSize = m_sourceFrameSize.isValid() ? m_sourceFrameSize : m_frameImage.size();
    const double sx = targetRect.width() / static_cast<double>(refSize.width());
    const double sy = targetRect.height() / static_cast<double>(refSize.height());
    return QPointF(targetRect.left() + imgPt.x() * sx,
                   targetRect.top() + imgPt.y() * sy);
}

QPointF OverlayCanvasWidget::widgetToImage(const QPointF& widPt, const QRectF& targetRect) const
{
    const QSize refSize = m_sourceFrameSize.isValid() ? m_sourceFrameSize : m_frameImage.size();
    const double sx = static_cast<double>(refSize.width()) / targetRect.width();
    const double sy = static_cast<double>(refSize.height()) / targetRect.height();
    return QPointF((widPt.x() - targetRect.left()) * sx,
                   (widPt.y() - targetRect.top()) * sy);
}

void OverlayCanvasWidget::drawArrow(QPainter& p, const QPointF& from, const QPointF& to, const QColor& color) const
{
    const QLineF line(from, to);
    if (line.length() < 1.0) {
        return;
    }

    p.save();
    p.setPen(QPen(color, 1.8));
    p.setBrush(color);
    p.drawLine(line);

    const double angle = std::atan2(-line.dy(), line.dx());
    const double arrowSize = 8.0;
    const QPointF p1 = to - QPointF(std::cos(angle + kPi / 6.0) * arrowSize,
                                    -std::sin(angle + kPi / 6.0) * arrowSize);
    const QPointF p2 = to - QPointF(std::cos(angle - kPi / 6.0) * arrowSize,
                                    -std::sin(angle - kPi / 6.0) * arrowSize);
    QPolygonF head;
    head << to << p1 << p2;
    p.drawPolygon(head);
    p.restore();
}

double OverlayCanvasWidget::chooseNiceScaleArcsec(double scaleArcsecPerPx, double pxScale)
{
    static constexpr std::array<double, 12> kCandidates = {
        1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0
    };
    const double targetWidgetPx = 95.0;
    double best = kCandidates.front();
    double bestDiff = std::abs(((best / scaleArcsecPerPx) * pxScale) - targetWidgetPx);
    for (double c : kCandidates) {
        const double wPx = (c / scaleArcsecPerPx) * pxScale;
        const double diff = std::abs(wPx - targetWidgetPx);
        if (wPx >= 30.0 && wPx <= 220.0 && diff < bestDiff) {
            best = c;
            bestDiff = diff;
        }
    }
    return best;
}

void OverlayCanvasWidget::paintEvent(QPaintEvent* /*event*/)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(5, 5, 5));

    const QRectF targetRect = computeTargetImageRect();
    if (targetRect.isEmpty()) {
        p.setPen(QColor(150, 150, 150));
        p.setFont(QFont(QStringLiteral("Segoe UI"), 11));
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("Sin imagen activa.\nElige una fuente y pulsa «▶ Iniciar»."));
        return;
    }

    p.setRenderHint(QPainter::Antialiasing, true);
    p.drawImage(targetRect, m_frameImage);

    const QSize refSize = m_sourceFrameSize.isValid() ? m_sourceFrameSize : m_frameImage.size();
    const double pxScale = targetRect.width() / static_cast<double>(refSize.width());

    // 1. Diafragma field_stop (Naranja #FF9100)
    if (m_geometry.field_stop.has_value()) {
        const auto& fs = *m_geometry.field_stop;
        const QPointF fsCenterW = imageToWidget(QPointF(fs.x_px, fs.y_px), targetRect);
        p.setPen(QPen(QColor("#FF9100"), 1.6));
        p.setBrush(Qt::NoBrush);
        if (fs.radius_px.has_value() && *fs.radius_px > 0.0) {
            const double rW = *fs.radius_px * pxScale;
            p.drawEllipse(fsCenterW, rW, rW);
        } else {
            p.drawEllipse(fsCenterW, 10.0, 10.0);
        }
    } else if (m_result.has_value() &&
               m_result->reference.name == "field_stop" &&
               m_result->reference.radius_px.has_value() &&
               *m_result->reference.radius_px > 0.0) {
        const QPointF fsCenterW =
            imageToWidget(QPointF(m_result->reference.x_px, m_result->reference.y_px), targetRect);
        const double rW = *m_result->reference.radius_px * pxScale;
        p.setPen(QPen(QColor("#FF9100"), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(fsCenterW, rW, rW);
    }

    // 2. Campo efectivo del C-SPAD: recuadro 73" x 73" ya resuelto desde calibración (Cian #00E5FF)
    if (m_geometry.cspad.has_value()) {
        const auto& c = *m_geometry.cspad;
        const QPointF cspadCenterW = imageToWidget(QPointF(c.center_x_px, c.center_y_px), targetRect);
        const double wW = c.width_px * pxScale;
        const double hW = c.height_px * pxScale;
        const double rollDeg = m_geometry.roll_deg.value_or(0.0);

        p.save();
        p.translate(cspadCenterW);
        p.rotate(-rollDeg);
        p.setPen(QPen(QColor("#00E5FF"), 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(-wW * 0.5, -hW * 0.5, wW, hW));
        p.restore();
    }

    // 3. Otras estrellas de campo (Verde #00E676; específico del modo Estrellas)
    if (m_result.has_value() &&
        m_result->mode == degoras::tracking::Mode::Stars &&
        !m_result->stars.empty()) {
        p.setPen(QPen(QColor("#00E676"), 1.5));
        p.setBrush(Qt::NoBrush);
        for (const auto& star : m_result->stars) {
            if (!std::isfinite(star.x_px) || !std::isfinite(star.y_px)) {
                continue;
            }
            const QPointF sw = imageToWidget(QPointF(star.x_px, star.y_px), targetRect);
            p.drawEllipse(sw, 7.0, 7.0);
        }
    }

    // 4. Trayectoria acumulada del objetivo (Amarillo #FFD600; principalmente en modo Satélite)
    if (m_result.has_value() &&
        m_result->mode == degoras::tracking::Mode::Satellite &&
        m_trajectory.size() >= 2) {
        QPainterPath path;
        path.moveTo(imageToWidget(m_trajectory.first(), targetRect));
        for (int i = 1; i < m_trajectory.size(); ++i) {
            path.lineTo(imageToWidget(m_trajectory[i], targetRect));
        }
        p.setPen(QPen(QColor("#FFD600"), 1.8));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }

    // 5. Centro geométrico de imagen (cruz fina) y Referencia activa (Magenta #FF00FF)
    const QPointF imgCenterW = imageToWidget(
        QPointF((static_cast<double>(refSize.width()) - 1.0) * 0.5,
                (static_cast<double>(refSize.height()) - 1.0) * 0.5),
        targetRect);
    p.setPen(QPen(QColor(255, 0, 255, 110), 1.0, Qt::DotLine));
    p.drawLine(QPointF(imgCenterW.x() - 10.0, imgCenterW.y()), QPointF(imgCenterW.x() + 10.0, imgCenterW.y()));
    p.drawLine(QPointF(imgCenterW.x(), imgCenterW.y() - 10.0), QPointF(imgCenterW.x(), imgCenterW.y() + 10.0));

    QPointF activeRefW = imgCenterW;
    if (m_result.has_value() &&
        std::isfinite(m_result->reference.x_px) &&
        std::isfinite(m_result->reference.y_px)) {
        activeRefW = imageToWidget(QPointF(m_result->reference.x_px, m_result->reference.y_px), targetRect);
        p.setPen(QPen(QColor("#FF00FF"), 1.8));
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(activeRefW.x() - 14.0, activeRefW.y()), QPointF(activeRefW.x() + 14.0, activeRefW.y()));
        p.drawLine(QPointF(activeRefW.x(), activeRefW.y() - 14.0), QPointF(activeRefW.x(), activeRefW.y() + 14.0));
        p.drawEllipse(activeRefW, 4.0, 4.0);
    }

    // 6. Objetivo principal (Rojo #FF2A2A; discontinuo si Held) y Haz láser (punta + apuntado + flecha)
    if (m_result.has_value()) {
        const auto& res = *m_result;
        const bool isBeamMode = (res.mode == degoras::tracking::Mode::Beam);

        if (res.vector.has_value() &&
            std::isfinite(res.vector->centroid_x_px) &&
            std::isfinite(res.vector->centroid_y_px)) {
            const QPointF targetW =
                imageToWidget(QPointF(res.vector->centroid_x_px, res.vector->centroid_y_px), targetRect);
            const bool isHeld = (res.vector->freshness == degoras::tracking::Freshness::Held);
            const Qt::PenStyle penStyle = isHeld ? Qt::DashLine : Qt::SolidLine;

            p.setPen(QPen(QColor("#FF2A2A"), 2.0, penStyle));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(targetW, 11.0, 11.0);
            p.drawLine(QPointF(targetW.x() - 16.0, targetW.y()), QPointF(targetW.x() - 6.0, targetW.y()));
            p.drawLine(QPointF(targetW.x() + 6.0, targetW.y()), QPointF(targetW.x() + 16.0, targetW.y()));
            p.drawLine(QPointF(targetW.x(), targetW.y() - 16.0), QPointF(targetW.x(), targetW.y() - 6.0));
            p.drawLine(QPointF(targetW.x(), targetW.y() + 6.0), QPointF(targetW.x(), targetW.y() + 16.0));

            if (!isBeamMode) {
                p.setPen(QPen(QColor(255, 255, 255, 130), 1.0, Qt::DotLine));
                p.drawLine(activeRefW, targetW);
            }
        }

        // Overlay específico del haz láser (principal en modo Beam o secundario si se ve el haz)
        const auto& beam = res.laser_beam;
        std::optional<QPointF> tipImg;
        if (beam.beam_seen && beam.tip_x_px.has_value() && beam.tip_y_px.has_value() &&
            std::isfinite(*beam.tip_x_px) && std::isfinite(*beam.tip_y_px)) {
            tipImg = QPointF(*beam.tip_x_px, *beam.tip_y_px);
        } else if (isBeamMode && res.vector.has_value() &&
                   std::isfinite(res.vector->centroid_x_px) &&
                   std::isfinite(res.vector->centroid_y_px)) {
            tipImg = QPointF(res.vector->centroid_x_px, res.vector->centroid_y_px);
        }

        if (tipImg.has_value()) {
            const QPointF tipW = imageToWidget(*tipImg, targetRect);
            if (!isBeamMode) {
                // Marca compacta del haz como detección secundaria (sin flecha dominante en modo Satélite/Estrellas)
                p.setPen(QPen(QColor("#FF5252"), 1.5, Qt::DotLine));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(tipW, 6.0, 6.0);
                p.drawLine(QPointF(tipW.x() - 8.0, tipW.y()), QPointF(tipW.x() + 8.0, tipW.y()));
                p.drawLine(QPointF(tipW.x(), tipW.y() - 8.0), QPointF(tipW.x(), tipW.y() + 8.0));
            } else {
                // Modo Haz láser: punto de apuntado + flecha amarilla de corrección desde la punta.
                // Si `aim` coincide con la punta (p. ej. offset 0 en modo Haz puro), apunta hacia la referencia activa.
                QPointF aimW = activeRefW;
                if (beam.aim_x_px.has_value() && beam.aim_y_px.has_value() &&
                    std::isfinite(*beam.aim_x_px) && std::isfinite(*beam.aim_y_px)) {
                    const QPointF candidateAimW =
                        imageToWidget(QPointF(*beam.aim_x_px, *beam.aim_y_px), targetRect);
                    if (QLineF(tipW, candidateAimW).length() >= 2.0) {
                        aimW = candidateAimW;
                    }
                }
                p.setPen(QPen(QColor("#FFD600"), 2.0));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(aimW, 6.0, 6.0);
                p.drawLine(QPointF(aimW.x() - 9.0, aimW.y()), QPointF(aimW.x() + 9.0, aimW.y()));
                p.drawLine(QPointF(aimW.x(), aimW.y() - 9.0), QPointF(aimW.x(), aimW.y() + 9.0));
                drawArrow(p, tipW, aimW, QColor("#FFD600"));
            }
        }
    }

    // 7. Ejes +Az / +El rotados según roll_deg (solo si hay orientación calibrada)
    if (m_geometry.roll_deg.has_value()) {
        const QPointF originAxes(targetRect.right() - 75.0, targetRect.top() + 75.0);
        const double axisLen = 42.0;
        const double rad = qDegreesToRadians(*m_geometry.roll_deg);
        const double azSign = m_geometry.mirrored ? -1.0 : 1.0;

        const QPointF azEnd(originAxes.x() + azSign * axisLen * qCos(rad),
                            originAxes.y() - axisLen * qSin(rad));
        const QPointF elEnd(originAxes.x() - azSign * axisLen * qSin(rad),
                            originAxes.y() - axisLen * qCos(rad));

        drawArrow(p, originAxes, azEnd, Qt::white);
        drawArrow(p, originAxes, elEnd, QColor("#80DEEA"));
        p.setPen(Qt::white);
        p.setFont(QFont(QStringLiteral("Segoe UI"), 9, QFont::Bold));
        p.drawText(azEnd + QPointF(4.0, 4.0), QStringLiteral("+Az"));
        p.setPen(QColor("#80DEEA"));
        p.drawText(elEnd + QPointF(-10.0, -5.0), QStringLiteral("+El"));
    }

    // 8. Barra de escala en arcosegundos (oculta con aviso si no hay escala utilizable)
    const QPointF scaleStart(targetRect.left() + 20.0, targetRect.bottom() - 22.0);
    if (m_geometry.scale_arcsec_per_px.has_value() && *m_geometry.scale_arcsec_per_px > 0.0) {
        const double scaleVal = *m_geometry.scale_arcsec_per_px;
        const double barArcsec = chooseNiceScaleArcsec(scaleVal, pxScale);
        const double barPxWidget = (barArcsec / scaleVal) * pxScale;
        const QPointF scaleEnd(scaleStart.x() + barPxWidget, scaleStart.y());

        p.fillRect(QRectF(scaleStart.x() - 6.0, scaleStart.y() - 22.0, qMax(barPxWidget + 14.0, 64.0), 30.0),
                   QColor(0, 0, 0, 165));
        p.setPen(QPen(Qt::white, 2.0));
        p.drawLine(scaleStart, scaleEnd);
        p.drawLine(QPointF(scaleStart.x(), scaleStart.y() - 4.0), QPointF(scaleStart.x(), scaleStart.y() + 4.0));
        p.drawLine(QPointF(scaleEnd.x(), scaleEnd.y() - 4.0), QPointF(scaleEnd.x(), scaleEnd.y() + 4.0));
        p.setFont(QFont(QStringLiteral("Segoe UI"), 9, QFont::Bold));
        p.drawText(QPointF(scaleStart.x(), scaleStart.y() - 7.0),
                   QStringLiteral("%1\"").arg(barArcsec, 0, 'f', 0));
    } else {
        p.fillRect(QRectF(scaleStart.x() - 6.0, scaleStart.y() - 20.0, 120.0, 26.0), QColor(0, 0, 0, 165));
        p.setPen(QColor("#FFB74D"));
        p.setFont(QFont(QStringLiteral("Segoe UI"), 9));
        p.drawText(QPointF(scaleStart.x(), scaleStart.y() - 3.0), QStringLiteral("Sin escala"));
    }

    // 9. Texto resumen en esquina superior izquierda (requisito ROA §4)
    if (m_result.has_value()) {
        const auto& res = *m_result;
        const QString labelPos = (res.mode == degoras::tracking::Mode::Beam)
            ? QStringLiteral("Punta haz")
            : QStringLiteral("Centroide");

        QString hudText;
        if (res.vector.has_value()) {
            const auto& v = *res.vector;
            const QString heldTag = (v.freshness == degoras::tracking::Freshness::Held)
                ? QStringLiteral(" [HELD]")
                : QString{};
            hudText = QStringLiteral(
                          "%1%2: (%3, %4) px\n"
                          "Desvío px: dx=%5  dy=%6\n"
                          "Cielo: dAz·cosEl=%7  dEl=%8  dAz=%9")
                          .arg(labelPos, heldTag)
                          .arg(v.centroid_x_px, 0, 'f', 1)
                          .arg(v.centroid_y_px, 0, 'f', 1)
                          .arg(v.dx_px, 0, 'f', 2)
                          .arg(v.dy_px, 0, 'f', 2)
                          .arg(formatOptArcsec(v.dAzCosEl_arcsec))
                          .arg(formatOptArcsec(v.dEl_arcsec))
                          .arg(formatOptArcsec(v.dAz_arcsec));
        } else {
            hudText = QStringLiteral("%1: --\nDesvío px: --\nCielo: --").arg(labelPos);
        }

        const QRectF hudRect(targetRect.left() + 14.0, targetRect.top() + 14.0, 410.0, 62.0);
        p.fillRect(hudRect, QColor(0, 0, 0, 170));
        p.setPen(res.vector.has_value() && res.vector->freshness == degoras::tracking::Freshness::Held
                     ? QColor("#FFB74D")
                     : QColor("#FFD600"));
        p.setFont(QFont(QStringLiteral("Consolas"), 9));
        p.drawText(hudRect.adjusted(8, 6, -8, -6), hudText);
    }
}
