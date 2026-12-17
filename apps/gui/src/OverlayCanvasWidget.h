#pragma once

#include <QImage>
#include <QPointF>
#include <QVector>
#include <QWidget>

enum class DemoMode {
    Satellite,
    Stars,
    Beam
};

class OverlayCanvasWidget : public QWidget
{
    Q_OBJECT

public:
    explicit OverlayCanvasWidget(QWidget *parent = nullptr);

    void setDemoMode(DemoMode mode);
    void setReferenceMode(const QString &refName);
    void setManualReferenceFromWidgetPos(const QPointF &widgetPos);
    void setManualClickEnabled(bool enabled);

    void setCspadOffsetArcsec(double dAzArcsec, double dElArcsec);
    void setBeamAimOffsetArcsec(double dAzArcsec, double dElArcsec);

signals:
    void manualReferencePicked(const QPointF &imageCoords);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    void buildSyntheticSkyImage();
    QRectF computeTargetImageRect() const;
    QPointF imageToWidget(const QPointF &imgPt, const QRectF &targetRect) const;
    QPointF widgetToImage(const QPointF &widPt, const QRectF &targetRect) const;
    QPointF arcsecOffsetToImagePx(double dazArcsec, double delArcsec) const;
    void drawArrow(QPainter &p, const QPointF &from, const QPointF &to, const QColor &color) const;

    QImage m_frameImage;
    DemoMode m_mode = DemoMode::Satellite;
    QString m_referenceName = QStringLiteral("sensor_center");
    bool m_manualClickEnabled = false;

    // Coordenadas de prueba en píxeles del sensor (resolución sintética 1280x854)
    QPointF m_sensorCenter{640.0, 427.0};
    QPointF m_fieldStopCenter{648.0, 422.0};
    double m_fieldStopRadiusPx = 260.0;

    // Campo efectivo del C-SPAD: 73" x 73" con offset configurable en Az/El
    double m_cspadSizeArcsec = 73.0;
    double m_cspadOffsetAzArcsec = 0.0;
    double m_cspadOffsetElArcsec = 0.0;

    QPointF m_manualRef{665.0, 410.0};

    QPointF m_targetCentroid{618.0, 441.0};
    // Punta del cono del haz láser (antes m_beamCentroid)
    QPointF m_beamTip{665.0, 410.0};
    // Offset configurable en Az/El sobre la posición del objeto para el punto de apuntado
    double m_beamAimOffsetAzArcsec = 0.0;
    double m_beamAimOffsetElArcsec = 0.0;

    QVector<QPointF> m_trajectory;
    QVector<QPointF> m_fieldStars;

    double m_scaleArcsecPerPx = 1.9325; // RASA-8 provisional
    double m_rollDeg = -0.76;
};