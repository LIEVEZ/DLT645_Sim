#ifndef RATESCHEDULECONFIGDIALOG_H
#define RATESCHEDULECONFIGDIALOG_H

#include <QDialog>
#include "Services/RateScheduleFrameBuilder.h"

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class FrameParseDialog;

/**
 * @brief 费率时段配置写帧生成对话框
 */
class RateScheduleConfigDialog : public QDialog
{
    Q_OBJECT

public:
    explicit RateScheduleConfigDialog(QWidget *parent = nullptr);
    ~RateScheduleConfigDialog();

    void setDefaultMeterAddress(const QString &address);
    void setDefaultMeterCredentials(const QString &password, const QString &operatorCode);
    void setIncludePrefixFE(bool includePrefixFE);
    void applyDarkTheme();
    void applyLightTheme();

signals:
    void dialogClosed();

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onParameterCountChanged();
    void onEditorChanged();
    void onDisplayFormatChanged(int index);
    void onCopySelectedClicked();
    void onCopyAllClicked();
    void onCopyJsonClicked();
    void onParseSelectedClicked();

private:
    void setupUI();
    QWidget *setupTargetGroup();
    QWidget *setupConfigGroup();
    QWidget *setupResultGroup();
    void rebuildYearZoneTable();
    void rebuildDayScheduleTabs();
    void resizeConfigToCounts();
    void refreshFrames();
    RateScheduleFrameRequest currentRequest() const;
    QString formatFrameHex(const QByteArray &rawFrame) const;
    QString compactFrameHex(const QByteArray &rawFrame) const;
    int selectedFrameRow() const;
    void applyTheme();
    void showFrameParseDialog(const QString &frameHex);

    QLineEdit *m_addressEdit;
    QLineEdit *m_permissionEdit;
    QLineEdit *m_passwordEdit;
    QLineEdit *m_operatorCodeEdit;
    QCheckBox *m_includePrefixFECheckBox;
    QComboBox *m_setComboBox;
    QSpinBox *m_yearZoneCountSpin;
    QSpinBox *m_dayScheduleTableCountSpin;
    QSpinBox *m_dayScheduleCountSpin;
    QSpinBox *m_rateCountSpin;
    QTableWidget *m_yearZoneTable;
    QTabWidget *m_dayScheduleTabWidget;
    QLabel *m_statusLabel;
    QTableWidget *m_frameTable;
    QPlainTextEdit *m_jsonEdit;
    QComboBox *m_displayFormatCombo;
    QPushButton *m_copySelectedButton;
    QPushButton *m_copyAllButton;
    QPushButton *m_copyJsonButton;
    QPushButton *m_parseSelectedButton;

    RateScheduleConfig m_config;
    QList<GeneratedRateScheduleFrame> m_frames;
    QString m_lastDefaultAddress;
    QString m_lastDefaultPassword;
    QString m_lastDefaultOperatorCode;
    bool m_lastDefaultIncludePrefixFE;
    bool m_isDarkTheme;
    bool m_updatingEditors;
    FrameParseDialog *m_frameParseDialog;
};

#endif // RATESCHEDULECONFIGDIALOG_H
