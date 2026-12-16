#include "OverlayCanvasWidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <random>





/*
NOTA (Esqueleto GUI - Issue #9 / #22):

Todos los valores geométricos de prueba (imagen sintética con semilla 42, coordenadas de estrellas, trayectoria, centros, radios y barra de 50") son datos ficticios 
(hardcoded) para validar el diseño visual. 

En la integración con core (issue #22 de plan-issues.md) saldrán de result::FrameResult y del resumen de calibración de sesión.
*/
OverlayCanvasWidget::OverlayCanvasWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(640, 440);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    // Trayectoria de prueba (amarillo)
    m_trajectory = {
        {575.0, 472.0},
        {584.0, 466.0},
        {592.0, 459.0},
        {601.0, 453.0},
        {610.0, 447.0},
        {618.0, 441.0}
    };

    // Estrellas de campo de prueba (verde)
    m_fieldStars = {
        {210.0, 180.0},
        {340.0, 690.0},
        {510.0, 230.0},
        {780.0, 195.0},
        {960.0, 320.0},
        {1040.0, 640.0},
        {430.0, 560.0},
        {855.0, 520.0}
    };

    buildSyntheticSkyImage();
}

void OverlayCanvasWidget::buildSyntheticSkyImage()
{
    const int w = 1280;
    const int h = 854;
    m_frameImage = QImage(w, h, QImage::Format_RGB32);

    std::mt19937 rng(42);
    std::normal_distribution<double> skyNoise(18.0, 4.0);

    for (int y = 0; y < h; ++y) {
        auto *scan = reinterpret_cast<QRgb *>(m_frameImage.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int v = qBound(4, static_cast<int>(skyNoise(rng)), 45);
            scan[x] = qRgb(v, v, v + 3);
        }
    }

    // Pintar manchas gaussianas simulando estrellas, objetivo y haz láser
    QPainter p(&m_frameImage);
    p.setRenderHint(QPainter::Antialiasing, true);

    auto drawStarBlob = [&p](const QPointF &center, double radius, const QColor &coreColor) {
        QRadialGradient grad(center, radius);
        grad.setColorAt(0.0, coreColor);
        grad.setColorAt(0.35, QColor(coreColor.red(), coreColor.green(), coreColor.blue(), 160));
        grad.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(grad);
        p.drawEllipse(center, radius, radius);
    };

    for (const QPointF &star : m_fieldStars) {
        drawStarBlob(star, 7.5, QColor(235, 240, 255));
    }

    // Objetivo principal (satélite/estrella guía)
    drawStarBlob(m_targetCentroid, 10.0, QColor(255, 255, 255));

    // Destello secundario del haz láser
    drawStarBlob(m_beamCentroid, 9.0, QColor(120, 255, 160));
}

void OverlayCanvasWidget::setDemoMode(DemoMode mode)
{
    m_mode = mode;
    update();
}

void OverlayCanvasWidget::setReferenceMode(const QString &refName)
{
    m_referenceName = refName;
    update();
}

void OverlayCanvasWidget::setManualClickEnabled(bool enabled)
{
    m_manualClickEnabled = enabled;
    setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
}

void OverlayCanvasWidget::setManualReferenceFromWidgetPos(const QPointF &widgetPos)
{
    const QRectF targetRect = computeTargetImageRect();
    if (!targetRect.contains(widgetPos)) {
        return;
    }
    m_manualRef = widgetToImage(widgetPos, targetRect);
    m_referenceName = QStringLiteral("manual");
    m_manualClickEnabled = false;
    setCursor(Qt::ArrowCursor);
    emit manualReferencePicked(m_manualRef);
    update();
}

void OverlayCanvasWidget::mousePressEvent(QMouseEvent *event)
{
    if (m_manualClickEnabled && event->button() == Qt::LeftButton) {
        setManualReferenceFromWidgetPos(event->position());
        event->accept();
        return;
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

QPointF OverlayCanvasWidget::imageToWidget(const QPointF &imgPt, const QRectF &targetRect) const
{
    const double sx = targetRect.width() / m_frameImage.width();
    const double sy = targetRect.height() / m_frameImage.height();
    return QPointF(targetRect.left() + imgPt.x() * sx,
                   targetRect.top() + imgPt.y() * sy);
}

QPointF OverlayCanvasWidget::widgetToImage(const QPointF &widPt, const QRectF &targetRect) const
{
    const double sx = m_frameImage.width() / targetRect.width();
    const double sy = m_frameImage.height() / targetRect.height();
    return QPointF((widPt.x() - targetRect.left()) * sx,
                   (widPt.y() - targetRect.top()) * sy);
}

void OverlayCanvasWidget::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(5, 5, 5));

    const QRectF targetRect = computeTargetImageRect();
    if (targetRect.isEmpty()) {
        return;
    }

    p.setRenderHint(QPainter::Antialiasing, true);
    p.drawImage(targetRect, m_frameImage);

    const double pxScale = targetRect.width() / m_frameImage.width();

    // 1. Diafragma field_stop (Naranja #FF9100)
    const QPointF fsCenterW = imageToWidget(m_fieldStopCenter, targetRect);
    const double fsRadiusW = m_fieldStopRadiusPx * pxScale;
    p.setPen(QPen(QColor("#FF9100"), 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(fsCenterW, fsRadiusW, fsRadiusW);

    // 2. Campo efectivo del C-SPAD (Cian #00E5FF)
    const QPointF cspadCenterW = imageToWidget(m_sensorCenter, targetRect);
    const double cspadRadiusW = m_cspadRadiusPx * pxScale;
    p.setPen(QPen(QColor("#00E5FF"), 1.5, Qt::DashLine));
    p.drawEllipse(cspadCenterW, cspadRadiusW, cspadRadiusW);

    // 3. Otras estrellas de campo (Verde #00E676)
    if (m_mode == DemoMode::Stars || m_mode == DemoMode::Satellite) {
        p.setPen(QPen(QColor("#00E676"), 1.5));
        for (const QPointF &star : m_fieldStars) {
            const QPointF sw = imageToWidget(star, targetRect);
            p.drawEllipse(sw, 7.0, 7.0);
        }
    }

    // 4. Trayectoria acumulada del objetivo (Amarillo #FFD600)
    if (m_mode != DemoMode::Beam && m_trajectory.size() >= 2) {
        QPainterPath path;
        path.moveTo(imageToWidget(m_trajectory.first(), targetRect));
        for (int i = 1; i < m_trajectory.size(); ++i) {
            path.lineTo(imageToWidget(m_trajectory[i], targetRect));
        }
        p.setPen(QPen(QColor("#FFD600"), 1.8));
        p.drawPath(path);
    }

    // 5. Centro de imagen / Referencia activa (Magenta #FF00FF)
    QPointF activeRefImg = m_sensorCenter;
    if (m_referenceName == QStringLiteral("field_stop")) {
        activeRefImg = m_fieldStopCenter;
    } else if (m_referenceName == QStringLiteral("manual")) {
        activeRefImg = m_manualRef;
    }

    const QPointF refW = imageToWidget(activeRefImg, targetRect);
    p.setPen(QPen(QColor("#FF00FF"), 1.8));
    p.drawLine(QPointF(refW.x() - 14.0, refW.y()), QPointF(refW.x() + 14.0, refW.y()));
    p.drawLine(QPointF(refW.x(), refW.y() - 14.0), QPointF(refW.x(), refW.y() + 14.0));
    p.drawEllipse(refW, 4.0, 4.0);

    // 6. Objetivo principal o haz láser activo (Rojo #FF2A2A)
    const QPointF activeTargetImg = (m_mode == DemoMode::Beam) ? m_beamCentroid : m_targetCentroid;
    const QPointF targetW = imageToWidget(activeTargetImg, targetRect);

    QPen targetPen(QColor("#FF2A2A"), 2.0);
    if (m_mode == DemoMode::Beam) {
        // En modo haz láser de prueba se muestra estilo congelado (Held) discontinuo
        targetPen.setStyle(Qt::DashLine);
    }
    p.setPen(targetPen);
    p.drawEllipse(targetW, 11.0, 11.0);
    p.drawLine(QPointF(targetW.x() - 16.0, targetW.y()), QPointF(targetW.x() - 6.0, targetW.y()));
    p.drawLine(QPointF(targetW.x() + 6.0, targetW.y()), QPointF(targetW.x() + 16.0, targetW.y()));
    p.drawLine(QPointF(targetW.x(), targetW.y() - 16.0), QPointF(targetW.x(), targetW.y() - 6.0));
    p.drawLine(QPointF(targetW.x(), targetW.y() + 6.0), QPointF(targetW.x(), targetW.y() + 16.0));

    // Vector visual entre referencia activa (magenta) y objetivo (rojo)
    p.setPen(QPen(QColor(255, 255, 255, 130), 1.0, Qt::DotLine));
    p.drawLine(refW, targetW);

    // 7. Ejes +Az / +El rotados según roll_deg (esquina superior derecha del lienzo)
    const QPointF originAxes(targetRect.right() - 75.0, targetRect.top() + 75.0);
    const double axisLen = 42.0;
    const double rad = qDegreesToRadians(m_rollDeg);

    // +Az hacia la derecha, +El hacia arriba (Y invertida en pantalla)
    const QPointF azEnd(originAxes.x() + axisLen * qCos(rad),
                        originAxes.y() - axisLen * qSin(rad));
    const QPointF elEnd(originAxes.x() - axisLen * qSin(rad),
                        originAxes.y() - axisLen * qCos(rad));

    p.setPen(QPen(Qt::white, 1.8));
    p.drawLine(originAxes, azEnd);
    p.drawLine(originAxes, elEnd);
    p.setFont(QFont(QStringLiteral("Segoe UI"), 9, QFont::Bold));
    p.drawText(azEnd + QPointF(4.0, 4.0), QStringLiteral("+Az"));
    p.drawText(elEnd + QPointF(-10.0, -5.0), QStringLiteral("+El"));

    // 8. Barra de escala en arcosegundos (esquina inferior izquierda)
    const double barArcsec = 50.0;
    const double barPxImg = barArcsec / m_scaleArcsecPerPx;
    const double barPxWidget = barPxImg * pxScale;
    const QPointF scaleStart(targetRect.left() + 20.0, targetRect.bottom() - 22.0);
    const QPointF scaleEnd(scaleStart.x() + barPxWidget, scaleStart.y());

    p.fillRect(QRectF(scaleStart.x() - 6.0, scaleStart.y() - 22.0, barPxWidget + 14.0, 30.0),
               QColor(0, 0, 0, 165));
    p.setPen(QPen(Qt::white, 2.0));
    p.drawLine(scaleStart, scaleEnd);
    p.drawLine(QPointF(scaleStart.x(), scaleStart.y() - 4.0), QPointF(scaleStart.x(), scaleStart.y() + 4.0));
    p.drawLine(QPointF(scaleEnd.x(), scaleEnd.y() - 4.0), QPointF(scaleEnd.x(), scaleEnd.y() + 4.0));
    p.drawText(QPointF(scaleStart.x(), scaleStart.y() - 7.0), QStringLiteral("50\""));

    // 9. Texto resumen en esquina superior izquierda (requisito ROA §4)
    const double dx = activeTargetImg.x() - activeRefImg.x();
    const double dy = activeTargetImg.y() - activeRefImg.y();
    const double dazCosEl = dx * m_scaleArcsecPerPx;
    const double del = -dy * m_scaleArcsecPerPx;

    const QRectF hudRect(targetRect.left() + 14.0, targetRect.top() + 14.0, 330.0, 62.0);
    p.fillRect(hudRect, QColor(0, 0, 0, 165));
    p.setPen(QColor("#FFD600"));
    p.setFont(QFont(QStringLiteral("Consolas"), 9));
    p.drawText(hudRect.adjusted(8, 6, -8, -6),
               QString("Centroide: (%1, %2) px\n"
                       "Desvío px: dx=%3  dy=%4\n"
                       "Cielo: dAz·cosEl=%5\"  dEl=%6\"")
                   .arg(activeTargetImg.x(), 0, 'f', 1)
                   .arg(activeTargetImg.y(), 0, 'f', 1)
                   .arg(dx, 0, 'f', 2)
                   .arg(dy, 0, 'f', 2)
                   .arg(dazCosEl, 0, 'f', 2)
                   .arg(del, 0, 'f', 2));
}