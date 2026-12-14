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

    QImage m_frameImage;
    DemoMode m_mode = DemoMode::Satellite;
    QString m_referenceName = QStringLiteral("sensor_center");
    bool m_manualClickEnabled = false;

    // Coordenadas de prueba en píxeles del sensor (resolución sintética 1280x854)
    QPointF m_sensorCenter{640.0, 427.0};
    QPointF m_fieldStopCenter{648.0, 422.0};
    double m_fieldStopRadiusPx = 260.0;
    double m_cspadRadiusPx = 95.0;
    QPointF m_manualRef{665.0, 410.0};

    QPointF m_targetCentroid{618.0, 441.0};
    QPointF m_beamCentroid{665.0, 410.0};
    QVector<QPointF> m_trajectory;
    QVector<QPointF> m_fieldStars;

    double m_scaleArcsecPerPx = 1.9325; // RASA-8 provisional
    double m_rollDeg = -0.76;
};