#pragma once

// C++ INCLUDES
#include <optional>
#include <utility>

// QT INCLUDES
#include <QMainWindow>
#include <QString>
#include <QStringList>

// PROJECT INCLUDES
#include "GuiSessionController.h"
#include "SessionOverlayGeometry.h"
#include "degoras/result/frame_result.hpp"

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDoubleSpinBox;
class QImage;
class QLabel;
class QPointF;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTimer;
class OverlayCanvasWidget;

/// Ventana principal de la consola de seguimiento (Parte B de la issue 22; interfaz_qt.md §2).
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onSourceTypeChanged(int index);
    void onBrowsePngClicked();
    void onStartClicked();
    void onStopClicked();
    void onResetClicked();
    void onModeChanged(bool checked);
    void onReferenceChanged(const QString& refName);
    void onManualRefClicked();
    void onManualRefPicked(const QPointF& imgPt);
    void onMountTransitToggled(bool active);
    void onAutoStretchToggled(bool enabled);
    void onCspadOffsetChanged();
    void onAboutClicked();

    void onFrameOutputReady(const QImage& image, const degoras::result::FrameResult& result);
    void onOverlayGeometryChanged(const degoras::gui::SessionOverlayGeometry& geometry);
    void onSessionFinished(degoras::tracking::SessionState finalState, const QString& failureMessage);
    void onConfigurationWarning(const QString& message);

private:
    void setupUi();
    void applyDarkStyle();
    degoras::tracking::Mode selectedMode() const;
    frame_source::PaceMode selectedPaceMode() const;
    degoras::calibration::BindOptions currentBindOptions() const;
    void updateStatusBadge(const degoras::result::FrameResult& result);
    void updateVectorPanel(const degoras::result::FrameResult& result);
    void updateCalibrationPanel(const degoras::result::FrameResult& result);
    void updateBottomBar(const degoras::result::FrameResult& result);
    void updateSessionControls(bool running);
    bool startSyntheticDemoSession();
    static QString defaultCalibrationJsonPath();

    degoras::gui::GuiSessionController* m_controller = nullptr;
    OverlayCanvasWidget* m_canvas = nullptr;

    // Barra superior — controles de sesión y operador
    QComboBox* m_comboFuente = nullptr;
    QPushButton* m_btnExaminar = nullptr;
    QComboBox* m_comboRitmo = nullptr;
    QSpinBox* m_spinPeriodoMs = nullptr;
    QRadioButton* m_rbSatelite = nullptr;
    QRadioButton* m_rbEstrellas = nullptr;
    QRadioButton* m_rbHaz = nullptr;
    QComboBox* m_comboRef = nullptr;
    QPushButton* m_btnRefManual = nullptr;
    QCheckBox* m_chkMonturaTransito = nullptr;
    QCheckBox* m_chkAutoStretch = nullptr;
    QDoubleSpinBox* m_spinCspadAz = nullptr;
    QDoubleSpinBox* m_spinCspadEl = nullptr;
    QDoubleSpinBox* m_spinBeamAimAz = nullptr;
    QDoubleSpinBox* m_spinBeamAimEl = nullptr;
    QPushButton* m_btnIniciar = nullptr;
    QPushButton* m_btnDetener = nullptr;
    QPushButton* m_btnReiniciar = nullptr;

    // Panel derecho — Bloque 1: Estado del seguimiento
    QLabel* m_lblBadgeEstado = nullptr;
    QLabel* m_lblSesionInput = nullptr;
    QLabel* m_lblMontura = nullptr;
    QLabel* m_lblDescartados = nullptr;

    // Panel derecho — Bloque 2: Vector de desvío
    QLabel* m_lblFrescura = nullptr;
    QLabel* m_lblDesvioPx = nullptr;
    QLabel* m_lblTituloCentroide = nullptr;
    QLabel* m_lblCentroide = nullptr;
    QLabel* m_lblDazCosEl = nullptr;
    QLabel* m_lblDel = nullptr;
    QLabel* m_lblDazEncoder = nullptr;

    // Panel derecho — Bloque 3: Calibración y métricas
    QLabel* m_lblCalibracion = nullptr;
    QLabel* m_lblRefActiva = nullptr;
    QLabel* m_lblFwhm = nullptr;
    QLabel* m_lblPicoSat = nullptr;
    QLabel* m_lblHaz = nullptr;
    QLabel* m_lblEstrellas = nullptr;

    // Barra inferior — Telemetría y avisos
    QLabel* m_lblTelemetria = nullptr;
    QLabel* m_lblAvisos = nullptr;

    QString m_pngDirectory;
    std::optional<std::pair<double, double>> m_manualRefPx;
    QStringList m_configWarnings;
    QTimer* m_periodDebounceTimer = nullptr;
    bool m_sessionActive = false;
};
