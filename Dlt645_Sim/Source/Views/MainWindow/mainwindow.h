#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QMap>
#include <QString>
#include <QStringList>

#include "Utils/LoggerTypes.h"

QT_BEGIN_NAMESPACE
namespace Ui
{
    class MainWindow;
}
QT_END_NAMESPACE

struct ConnectionConfig;
struct ConnectionInfo;
struct MeterInfo;
struct ProtocolFrame;
class QAction;
class CommunicationDialog;
class ConnectionManager;
class DataTableWidget;
class DeviceTreeWidget;
class EventRecordDialog;
class FrameParseDialog;
class DataItemManualDialog;
class QLabel;
class MainWindowViewModel;
class MasterQueryDialog;
class MeterPasswordDialog;
class MeterDataStore;
class MeterModel;
class OperationLogWidget;
class ProtocolController;
class QSplitter;
class QStackedWidget;
class QTimer;
class QueryFrameDialog;
class RateScheduleConfigDialog;
class SerialController;
class TcpController;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    void onNewConnection();
    void onNewMeterDialog();
    void onOpenConnection();
    void onCloseConnection();
    void onRealTimeDataRotationTimeout();
    void onConnectionStateChanged(const QString &connectionAlias, bool connected);
    void onProtocolFrameReceived(const QString &connectionAlias,
                                 const ProtocolFrame &frame,
                                 const QByteArray &rawFrame);
    void onProtocolFrameSent(const QString &connectionAlias,
                             const ProtocolFrame &frame,
                             const QByteArray &rawFrame);
    void onRawDataReceived(const QString &connectionAlias, const QByteArray &data);
    void onRawDataSent(const QString &connectionAlias, const QByteArray &data);
    void onCommunicationInteraction();
    void onMasterQueryWindow();
    void onCommunicationDialogClosed();
    void onMasterQueryDialogClosed();
    void onQueryFrameGenerator();
    void onQueryFrameDialogClosed();
    void onRateScheduleConfigDialog();
    void onRateScheduleConfigDialogClosed();
    void onFrameParseDialog();
    void onDataItemManualDialog();
    void onMeterPasswordGenerator();
    void onMeterPasswordDialogClosed();
    void onLoggerLogEntryAdded(LogLevel level, const QDateTime &timestamp, const QString &message);
    void onImportConfiguration();
    void onExportConfiguration();

    void onSearchTextChanged(const QString &text);
    void onConnectionSelected(const QString &connectionAlias);
    void onMeterSelected(const QString &meterAlias);
    void onMeterInfoSelected(const MeterInfo &meterInfo);
    void onOpenConnectionRequested(const QString &connectionAlias);
    void onCloseConnectionRequested(const QString &connectionAlias);
    void onDeleteConnectionRequested(const QString &connectionAlias);
    void onDeleteAllMetersRequested(const QString &connectionAlias);
    void onEditConnectionRequested(const QString &connectionAlias);
    void onNewMeterRequested(const QString &connectionAlias);
    void onBatchNewMeterDialog();
    void onBatchNewMeterRequested(const QString &connectionAlias);
    void onDeleteMeterRequested(const QString &connectionAlias, const QString &meterAddress);
    void onEventRecordSettingsRequested(const QString &connectionAlias, const QString &meterAddress);
    void onRandomizeAllMetersRequested();
    void onToggleDarkTheme(bool enabled);
    void onToggleLightTheme(bool enabled);

private:
    void attachMeterPersistence(MeterModel *meterModel);
    void setupUI();
    void setupConnections();
    void setupMenuBar();
    void setupToolBar();
    void setupStatusBar();
    void applyDarkTheme();
    void applyLightTheme();
    void updateConnectionStatus(bool connected);
    void updateToolBarButtons();
    void updateCommunicationDialogState();
    void updateMasterQueryDialogState();
    void updateQueryFrameDialogState();
    void updateRateScheduleConfigDialogState();
    void updateFrameParseDialogState();
    DeviceTreeWidget *deviceTreeWidget() const;
    QStringList collectMeterAddresses() const;
    QStringList collectMeterAddressesForConnection(const QString &connectionAlias) const;
    MeterInfo findMeterInfo(const QString &connectionAlias, const QString &meterAddress) const;
    void removeMeterModel(const QString &address);
    void clearMeterModels(const QStringList &addresses);
    MeterModel *createMeterModel(const QString &connectionAlias, const MeterInfo &meterInfo);
    ProtocolController *ensureProtocolController(const QString &connectionAlias);
    ProtocolController *protocolController(const QString &connectionAlias) const;
    void attachProtocolTransport(const QString &connectionAlias);
    void removeProtocolController(const QString &connectionAlias);
    void refreshProtocolMeters();
    bool openConnectionInternal(const QString &connectionAlias, const ConnectionConfig &config, bool addConnectionNode);
    void closeConnectionInternal(const QString &connectionAlias);
    void applyCurrentMeter(const MeterInfo &meterInfo);
    void clearCurrentMeter();
    void refreshMeterPresence();
    void updateRealTimeDataDisplay(bool advancePhase = false);

    Ui::MainWindow *ui;

    ConnectionManager *m_connectionManager;
    MainWindowViewModel *m_viewModel;
    OperationLogWidget *m_operationLogWidget;
    DataTableWidget *m_dataTableWidget;

    QSplitter *m_mainSplitter;
    QSplitter *m_bottomSplitter;
    QStackedWidget *m_connectionButtonStack;
    QLabel *m_connectionStatusLabel;
    QLabel *m_meterAddressLabel;
    QWidget *m_realTimeBarWidget;
    QLabel *m_realTimeDataLabel;
    QTimer *m_realTimeDataTimer;
    int m_realTimePhaseIndex;

    QAction *m_newConnectionAction;
    QAction *m_newMeterAction;
    QAction *m_batchNewMeterAction;
    QAction *m_openConnectionAction;
    QAction *m_openConnectionSeparatorAction;
    QAction *m_closeConnectionAction;
    QAction *m_closeConnectionSeparatorAction;
    QAction *m_commInteractionAction;
    QAction *m_masterQueryAction;
    QAction *m_queryFrameAction;
    QAction *m_frameParseAction;
    QAction *m_dataItemManualAction;
    QAction *m_darkThemeAction;
    QAction *m_lightThemeAction;

    CommunicationDialog *m_communicationDialog;
    MasterQueryDialog *m_masterQueryDialog;
    MeterPasswordDialog *m_meterPasswordDialog;
    QueryFrameDialog *m_queryFrameDialog;
    RateScheduleConfigDialog *m_rateScheduleConfigDialog;
    FrameParseDialog *m_frameParseDialog;
    DataItemManualDialog *m_dataItemManualDialog;
    MeterDataStore *m_meterDataStore;
    QMap<QString, ProtocolController *> m_protocolControllers;
    QMap<QString, MeterModel *> m_meterModelsByAddress;
    MeterModel *m_currentMeterModel;
};

#endif // MAINWINDOW_H
