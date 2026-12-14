#include "MainWindow.h"
#include "OverlayCanvasWidget.h"

#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("DEGORAS SLR Autocenter — Esqueleto GUI"));
    resize(1240, 760);
    setupUi();
    applyDarkStyle();
}

void MainWindow::setupUi()
{
    auto *central = new QWidget(this);
    setCentralWidget(central);

    auto *mainLayout = new QVBoxLayout(central);
    mainLayout->setSpacing(8);

    // --- Barra superior ---
    auto *topBar = new QFrame(central);
    topBar->setObjectName(QStringLiteral("topBar"));
    auto *topLayout = new QHBoxLayout(topBar);
    topLayout->setSpacing(10);

    topLayout->addWidget(new QLabel(QStringLiteral("Fuente:"), topBar));
    m_comboFuente = new QComboBox(topBar);
    m_comboFuente->addItems({
        QStringLiteral("Muestra sintética (Overlay prueba)"),
        QStringLiteral("Carpeta PNG (Futuro)"),
        QStringLiteral("Vídeo AVI (Futuro)"),
        QStringLiteral("Cámara DegorasZwoASI (Futuro)")
    });
    topLayout->addWidget(m_comboFuente);

    topLayout->addWidget(new QLabel(QStringLiteral("Modo:"), topBar));
    m_rbSatelite = new QRadioButton(QStringLiteral("Satélite"), topBar);
    m_rbEstrellas = new QRadioButton(QStringLiteral("Estrellas"), topBar);
    m_rbHaz = new QRadioButton(QStringLiteral("Haz láser"), topBar);
    m_rbSatelite->setChecked(true);
    topLayout->addWidget(m_rbSatelite);
    topLayout->addWidget(m_rbEstrellas);
    topLayout->addWidget(m_rbHaz);

    topLayout->addWidget(new QLabel(QStringLiteral("Referencia:"), topBar));
    m_comboRef = new QComboBox(topBar);
    m_comboRef->addItems({
        QStringLiteral("sensor_center"),
        QStringLiteral("field_stop"),
        QStringLiteral("receiver_axis"),
        QStringLiteral("frame_center"),
        QStringLiteral("manual")
    });
    topLayout->addWidget(m_comboRef);

    topLayout->addStretch();

    m_btnRefManual = new QPushButton(QStringLiteral("Marcar Ref. Manual"), topBar);
    auto *btnIniciar = new QPushButton(QStringLiteral("▶ Iniciar"), topBar);
    btnIniciar->setObjectName(QStringLiteral("btnIniciar"));
    auto *btnDetener = new QPushButton(QStringLiteral("■ Detener"), topBar);
    btnDetener->setObjectName(QStringLiteral("btnDetener"));
    auto *btnReiniciar = new QPushButton(QStringLiteral("↺ Reiniciar"), topBar);
    auto *btnAcerca = new QPushButton(QStringLiteral("Acerca de"), topBar);

    topLayout->addWidget(m_btnRefManual);
    topLayout->addWidget(btnIniciar);
    topLayout->addWidget(btnDetener);
    topLayout->addWidget(btnReiniciar);
    topLayout->addWidget(btnAcerca);

    mainLayout->addWidget(topBar);

    // --- Zona central (70 % visor + 30 % panel lateral) ---
    auto *centerLayout = new QHBoxLayout();
    centerLayout->setSpacing(10);

    m_canvas = new OverlayCanvasWidget(central);
    centerLayout->addWidget(m_canvas, 7);

    auto *sideLayout = new QVBoxLayout();
    sideLayout->setSpacing(8);

    // Bloque 1: Estado del seguimiento
    auto *grpEstado = new QGroupBox(QStringLiteral("ESTADO DEL SEGUIMIENTO"), central);
    auto *layEstado = new QVBoxLayout(grpEstado);
    m_lblBadgeEstado = new QLabel(QStringLiteral("● SIGUIENDO (ACTIVO)"), grpEstado);
    m_lblBadgeEstado->setObjectName(QStringLiteral("lblBadgeEstado"));
    m_lblBadgeEstado->setAlignment(Qt::AlignCenter);
    layEstado->addWidget(m_lblBadgeEstado);
    layEstado->addWidget(new QLabel(QStringLiteral("Sesión: Running  |  Input: Ok"), grpEstado));
    layEstado->addWidget(new QLabel(QStringLiteral("Montura: Inactive (Enlace OK)"), grpEstado));
    layEstado->addWidget(new QLabel(QStringLiteral("Descartados (Realtime): 0"), grpEstado));
    sideLayout->addWidget(grpEstado);

    // Bloque 2: Vector de desvío
    auto *grpVector = new QGroupBox(QStringLiteral("VECTOR DE DESVÍO"), central);
    auto *formVector = new QFormLayout(grpVector);
    m_lblFrescura = new QLabel(QStringLiteral("FRESH (frame #42 · 0 fr)"), grpVector);
    m_lblFrescura->setObjectName(QStringLiteral("lblFrescura"));
    formVector->addRow(QStringLiteral("Frescura:"), m_lblFrescura);
    formVector->addRow(QStringLiteral("Desvío (px):"), new QLabel(QStringLiteral("dx: -22.00 px  |  dy: +14.00 px"), grpVector));
    formVector->addRow(QStringLiteral("Centroide:"), new QLabel(QStringLiteral("(618.0, 441.0) px"), grpVector));
    formVector->addRow(QStringLiteral("dAz·cos(El):"), new QLabel(QStringLiteral("-42.52\""), grpVector));
    formVector->addRow(QStringLiteral("dEl:"), new QLabel(QStringLiteral("-27.06\""), grpVector));
    formVector->addRow(QStringLiteral("dAz (encoder):"), new QLabel(QStringLiteral("-60.13\""), grpVector));
    sideLayout->addWidget(grpVector);

    // Bloque 3: Calibración y métricas
    auto *grpMetricas = new QGroupBox(QStringLiteral("CALIBRACIÓN Y MÉTRICAS"), central);
    auto *formMetricas = new QFormLayout(grpMetricas);
    formMetricas->addRow(QStringLiteral("Calibración:"), new QLabel(QStringLiteral("Ready (Provisional)"), grpMetricas));
    m_lblRefActiva = new QLabel(QStringLiteral("sensor_center (640.0, 427.0)"), grpMetricas);
    formMetricas->addRow(QStringLiteral("Referencia:"), m_lblRefActiva);
    formMetricas->addRow(QStringLiteral("FWHM:"), new QLabel(QStringLiteral("2.2 px (4.25\")"), grpMetricas));
    formMetricas->addRow(QStringLiteral("Pico / Sat.:"), new QLabel(QStringLiteral("41120 ADU  |  Sat: No"), grpMetricas));
    m_lblHaz = new QLabel(QStringLiteral("Visto (secundario)"), grpMetricas);
    formMetricas->addRow(QStringLiteral("Haz láser:"), m_lblHaz);
    sideLayout->addWidget(grpMetricas);

    sideLayout->addStretch();
    centerLayout->addLayout(sideLayout, 3);
    mainLayout->addLayout(centerLayout, 1);

    // --- Barra inferior ---
    auto *bottomBar = new QFrame(central);
    bottomBar->setObjectName(QStringLiteral("bottomBar"));
    auto *bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->addWidget(new QLabel(QStringLiteral("Cámara: ASI2600MM  |  Frame #42  |  Datos de prueba sintéticos"), bottomBar));
    bottomLayout->addStretch();
    bottomLayout->addWidget(new QLabel(QStringLiteral("Avisos: Ninguno (Esqueleto GUI sin procesado)"), bottomBar));
    mainLayout->addWidget(bottomBar);

    // Conexiones de prueba
    connect(m_rbSatelite, &QRadioButton::toggled, this, &MainWindow::onModeChanged);
    connect(m_rbEstrellas, &QRadioButton::toggled, this, &MainWindow::onModeChanged);
    connect(m_rbHaz, &QRadioButton::toggled, this, &MainWindow::onModeChanged);
    connect(m_comboRef, &QComboBox::currentTextChanged, this, &MainWindow::onReferenceChanged);
    connect(m_btnRefManual, &QPushButton::clicked, this, &MainWindow::onManualRefClicked);
    connect(m_canvas, &OverlayCanvasWidget::manualReferencePicked, this, &MainWindow::onManualRefPicked);
    connect(btnAcerca, &QPushButton::clicked, this, &MainWindow::onAboutClicked);
}

void MainWindow::onModeChanged()
{
    if (m_rbSatelite->isChecked()) {
        m_canvas->setDemoMode(DemoMode::Satellite);
        m_lblBadgeEstado->setText(QStringLiteral("● SIGUIENDO (ACTIVO)"));
        m_lblBadgeEstado->setStyleSheet(QStringLiteral("background-color: #2E7D32; color: white; border-radius: 6px; padding: 10px; font-weight: bold;"));
        m_lblFrescura->setText(QStringLiteral("FRESH (frame #42 · 0 fr)"));
        m_lblHaz->setText(QStringLiteral("Visto (secundario)"));
    } else if (m_rbEstrellas->isChecked()) {
        m_canvas->setDemoMode(DemoMode::Stars);
        m_lblBadgeEstado->setText(QStringLiteral("● SIGUIENDO ESTRELLA GUÍA"));
        m_lblBadgeEstado->setStyleSheet(QStringLiteral("background-color: #2E7D32; color: white; border-radius: 6px; padding: 10px; font-weight: bold;"));
        m_lblFrescura->setText(QStringLiteral("FRESH (8 estrellas campo)"));
        m_lblHaz->setText(QStringLiteral("Visto (secundario)"));
    } else if (m_rbHaz->isChecked()) {
        m_canvas->setDemoMode(DemoMode::Beam);
        m_lblBadgeEstado->setText(QStringLiteral("⏸ SIGUIENDO (HELD · 4 fr)"));
        m_lblBadgeEstado->setStyleSheet(QStringLiteral("background-color: #EF6C00; color: white; border-radius: 6px; padding: 10px; font-weight: bold;"));
        m_lblFrescura->setText(QStringLiteral("HELD (hace 4 fr / 1.1 s)"));
        m_lblHaz->setText(QStringLiteral("No visto en este frame (retenido)"));
    }
}

void MainWindow::onReferenceChanged(const QString &refName)
{
    m_canvas->setReferenceMode(refName);
    if (refName == QStringLiteral("receiver_axis")) {
        m_lblRefActiva->setText(QStringLiteral("receiver_axis (Supuesto)"));
    } else if (refName == QStringLiteral("field_stop")) {
        m_lblRefActiva->setText(QStringLiteral("field_stop (Inicial JSON)"));
    } else {
        m_lblRefActiva->setText(refName);
    }
}

void MainWindow::onManualRefClicked()
{
    m_canvas->setManualClickEnabled(true);
    m_lblRefActiva->setText(QStringLiteral("Haz clic sobre la imagen..."));
}

void MainWindow::onManualRefPicked(const QPointF &imgPt)
{
    m_comboRef->setCurrentText(QStringLiteral("manual"));
    m_lblRefActiva->setText(QString("manual (%1, %2)")
                                .arg(imgPt.x(), 0, 'f', 1)
                                .arg(imgPt.y(), 0, 'f', 1));
}

void MainWindow::onAboutClicked()
{
    QMessageBox::about(
        this,
        QStringLiteral("Acerca de DEGORAS SLR Autocenter"),
        QStringLiteral(
            "<b>DEGORAS SLR Autocenter</b> — Consola de Seguimiento (Esqueleto GUI)<br><br>"
            "Licencia del proyecto: <b>GPL-3.0-or-later</b>.<br>"
            "Incluye soporte previsto para componentes bajo <b>MPL-2.0</b> y "
            "atribución al <i>IAU Working Group on Star Names (WGSN)</i> por el catálogo <b>IAU-CSN</b>."));
}

void MainWindow::applyDarkStyle()
{
    setStyleSheet(QStringLiteral(
        "QWidget { background-color: #121212; color: #E0E0E0; font-family: 'Segoe UI', Arial, sans-serif; font-size: 13px; }"
        "QGroupBox { border: 1px solid #2C2C2C; border-radius: 6px; margin-top: 14px; padding-top: 8px; font-weight: bold; color: #90CAF9; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 6px; }"
        "QComboBox { background-color: #1E1E1E; border: 1px solid #3A3A3A; border-radius: 4px; padding: 4px 10px; color: #FFFFFF; }"
        "QPushButton { background-color: #1E1E1E; color: #E0E0E0; border: 1px solid #424242; border-radius: 4px; padding: 5px 12px; font-weight: bold; }"
        "QPushButton:hover { background-color: #2C2C2C; border-color: #90CAF9; }"
        "QPushButton#btnIniciar { color: #00E676; border-color: #2E7D32; }"
        "QPushButton#btnDetener { color: #FF5252; border-color: #C62828; }"
        "QRadioButton { spacing: 7px; padding: 4px 10px; border-radius: 4px; border: 1px solid transparent; color: #B0B0B0; }"
        "QRadioButton:checked { background-color: #1B2E24; border: 1px solid #00E676; color: #FFFFFF; font-weight: bold; }"
        "QRadioButton::indicator { width: 12px; height: 12px; border-radius: 7px; border: 2px solid #757575; background-color: #181818; }"
        "QRadioButton::indicator:checked { border: 2px solid #00E676; background-color: #00E676; }"
        "QLabel#lblBadgeEstado { background-color: #2E7D32; color: #FFFFFF; border-radius: 6px; padding: 10px; font-size: 14px; font-weight: bold; }"
        "QLabel#lblFrescura { color: #00E676; font-weight: bold; }"
        "QFrame#topBar, QFrame#bottomBar { background-color: #181818; border: 1px solid #2A2A2A; border-radius: 6px; }"
    ));
}