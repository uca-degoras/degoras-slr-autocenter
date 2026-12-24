#pragma once

#include <QMainWindow>

class QComboBox;
class QLabel;
class QPushButton;
class QRadioButton;
class OverlayCanvasWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

private slots:
    void onModeChanged();
    void onReferenceChanged(const QString &refName);
    void onManualRefClicked();
    void onManualRefPicked(const QPointF &imgPt);
    void onAboutClicked();

private:
    void setupUi();
    void applyDarkStyle();

    OverlayCanvasWidget *m_canvas = nullptr;

    QComboBox *m_comboFuente = nullptr;
    QRadioButton *m_rbSatelite = nullptr;
    QRadioButton *m_rbEstrellas = nullptr;
    QRadioButton *m_rbHaz = nullptr;
    QComboBox *m_comboRef = nullptr;
    QPushButton *m_btnRefManual = nullptr;

    QLabel *m_lblBadgeEstado = nullptr;
    QLabel *m_lblFrescura = nullptr;
    QLabel *m_lblRefActiva = nullptr;
    QLabel *m_lblHaz = nullptr;
};