#pragma once

// C++ INCLUDES
#include <cstdint>
#include <optional>

// QT INCLUDES
#include <QImage>
#include <QPointF>
#include <QVector>
#include <QWidget>

// PROJECT INCLUDES
#include "SessionOverlayGeometry.h"
#include "degoras/result/frame_result.hpp"

/// Visor de imagen y overlay vectorial del ROA (Parte B de la issue 22; interfaz_qt.md §3).
class OverlayCanvasWidget : public QWidget
{
    Q_OBJECT

public:
    explicit OverlayCanvasWidget(QWidget* parent = nullptr);

    /// Recibe el fotograma real (`QImage`), su tamaño original en píxeles de fotograma (para mapear
    /// el overlay aunque la vista previa esté submuestreada) y su `FrameResult`.
    void setFrameOutput(
        const QImage& image,
        const degoras::result::FrameResult& result,
        const QSize& sourceFrameSize = {});

    /// Recibe la geometría estática de calibración de la sesión (escala, giro, field_stop, C-SPAD).
    void setOverlayGeometry(const degoras::gui::SessionOverlayGeometry& geometry);

    /// Limpia la trayectoria acumulada (al reiniciar o iniciar una nueva serie).
    void clearTrajectory();

    /// Activa/desactiva la selección por clic sobre la imagen para fijar referencia manual.
    void setManualClickEnabled(bool enabled);

signals:
    void manualReferencePicked(const QPointF& imageCoords);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    static constexpr int kMaxTrajectoryPoints = 2000;

    QRectF computeTargetImageRect() const;
    QPointF imageToWidget(const QPointF& imgPt, const QRectF& targetRect) const;
    QPointF widgetToImage(const QPointF& widPt, const QRectF& targetRect) const;
    void drawArrow(QPainter& p, const QPointF& from, const QPointF& to, const QColor& color) const;
    static double chooseNiceScaleArcsec(double scaleArcsecPerPx, double pxScale);

    QImage m_frameImage;
    QSize m_sourceFrameSize;
    std::optional<degoras::result::FrameResult> m_result;
    degoras::gui::SessionOverlayGeometry m_geometry;
    QVector<QPointF> m_trajectory;
    std::optional<std::uint64_t> m_lastTrajectoryFrame;
    bool m_manualClickEnabled = false;
};
