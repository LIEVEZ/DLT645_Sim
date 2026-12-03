#include "MasterQueryDialog.h"

#include "Models/CategoryCatalog.h"
#include "Models/DataItem.h"
#include "Models/MeterModel.h"
#include "Utils/DLT645FrameFormatter.h"
#include "Utils/UiTheme.h"
#include "Utils/WindowBehavior.h"
#include "Views/Common/CategoryTreeComboBox.h"
#include "Views/Common/FrameParseResultWidget.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QFormLayout>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QWidget>
#include <QtConcurrent/QtConcurrent>
#include <QVBoxLayout>

namespace
{
    // 筛选结果超过该行数时只渲染前若干项，避免一次性创建上万个列表项。
    constexpr int kMaxFilterResultRows = 500;

    QSerialPort::DataBits dataBitsFromText(const QString &text)
    {
        if (text == QStringLiteral("5"))
        {
            return QSerialPort::Data5;
        }
        if (text == QStringLiteral("6"))
        {
            return QSerialPort::Data6;
        }
        if (text == QStringLiteral("7"))
        {
            return QSerialPort::Data7;
        }
        return QSerialPort::Data8;
    }

    QSerialPort::Parity parityFromText(const QString &text)
    {
        if (text == QStringLiteral("None"))
        {
            return QSerialPort::NoParity;
        }
        if (text == QStringLiteral("Odd"))
        {
            return QSerialPort::OddParity;
        }
        if (text == QStringLiteral("Mark"))
        {
            return QSerialPort::MarkParity;
        }
        if (text == QStringLiteral("Space"))
        {
            return QSerialPort::SpaceParity;
        }
        return QSerialPort::EvenParity;
    }

    QString resultSummary(const MasterQueryResult &result)
    {
        if (!result.errorText.isEmpty())
        {
            return result.errorText;
        }

        if (!result.rawResponse.isEmpty())
        {
            return DLT645FrameFormatter::formatHex(result.rawResponse);
        }

        return QString();
    }

    struct RemoteControlCommandDefinition
    {
        quint8 command;
        QString name;
    };

    QList<RemoteControlCommandDefinition> remoteControlCommandDefinitions()
    {
        return {
            {0x1A, QStringLiteral("跳闸")},
            {0x1B, QStringLiteral("合闸")},
            {0x1C, QStringLiteral("直接合闸")},
            {0x2A, QStringLiteral("报警")},
            {0x2B, QStringLiteral("报警解除")},
            {0x3A, QStringLiteral("保电")},
            {0x3B, QStringLiteral("保电解除")}};
    }

    char toBcdByte(int value)
    {
        return static_cast<char>(((value / 10) << 4) | (value % 10));
    }

    QByteArray remoteControlTimeParameters(const QDateTime &dateTime)
    {
        const QDate date = dateTime.date();
        const QTime time = dateTime.time();

        QByteArray parameters;
        parameters.reserve(7);
        parameters.append(static_cast<char>(0x00));
        parameters.append(toBcdByte(time.second()));
        parameters.append(toBcdByte(time.minute()));
        parameters.append(toBcdByte(time.hour()));
        parameters.append(toBcdByte(date.day()));
        parameters.append(toBcdByte(date.month()));
        parameters.append(toBcdByte(date.year() % 100));
        return parameters;
    }

    QDateTime remoteControlDateTimeFromText(const QString &text)
    {
        return QDateTime::fromString(text.trimmed(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }

    // 直接发送输入的归一化：大写、去空白，校验偶数个十六进制字符
    QByteArray normalizedRawHex(const QString &input, QString *errorMessage)
    {
        if (errorMessage)
        {
            errorMessage->clear();
        }

        QString normalized = input.toUpper();
        normalized.remove(QRegularExpression(QStringLiteral("\\s+")));
        if (normalized.isEmpty())
        {
            return QByteArray();
        }

        if (normalized.size() % 2 != 0)
        {
            if (errorMessage)
            {
                *errorMessage = QString::fromUtf8("HEX 字符数量必须为偶数。");
            }
            return QByteArray();
        }

        if (normalized.contains(QRegularExpression(QStringLiteral("[^0-9A-F]"))))
        {
            if (errorMessage)
            {
                *errorMessage = QString::fromUtf8("输入包含非十六进制字符，请检查后重试。");
            }
            return QByteArray();
        }

        return QByteArray::fromHex(normalized.toLatin1());
    }

    void applyTextEditPalette(QTextEdit *textEdit, const ui::ThemePalette &palette)
    {
        if (!textEdit)
        {
            return;
        }

        const QColor backgroundColor(palette.panelBg);
        const QColor textColor(palette.text);

        QPalette textEditPalette = textEdit->palette();
        textEditPalette.setColor(QPalette::Base, backgroundColor);
        textEditPalette.setColor(QPalette::Text, textColor);
        textEditPalette.setColor(QPalette::PlaceholderText, textColor);
        textEdit->setPalette(textEditPalette);

        QWidget *viewport = textEdit->viewport();
        if (viewport)
        {
            QPalette viewportPalette = viewport->palette();
            viewportPalette.setColor(QPalette::Window, backgroundColor);
            viewportPalette.setColor(QPalette::Base, backgroundColor);
            viewportPalette.setColor(QPalette::Text, textColor);
            viewport->setPalette(viewportPalette);
            viewport->setAutoFillBackground(true);
        }
    }

    bool isFreezeRecordCategoryName(const QString &categoryName)
    {
        static const QStringList names = {
            QStringLiteral("定时冻结"),
            QStringLiteral("瞬时冻结"),
            QStringLiteral("时区切换冻结"),
            QStringLiteral("日时段切换冻结"),
            QStringLiteral("分时费率切换冻结"),
            QStringLiteral("日冻结"),
            QStringLiteral("阶梯切换冻结")};
        return names.contains(categoryName);
    }

    int freezeRecordIndexFromLabel(const QString &label)
    {
        static const QRegularExpression pattern(QStringLiteral("^上(\\d+)次$"));
        const QRegularExpressionMatch match = pattern.match(label);
        if (!match.hasMatch())
        {
            return 0;
        }

        bool ok = false;
        const int recordIndex = match.captured(1).toInt(&ok);
        return ok && recordIndex >= 1 && recordIndex <= MeterModel::kFreezeRecordCount ? recordIndex : 0;
    }

    using namespace CategoryCatalog;
}

MasterQueryDialog::MasterQueryDialog(QWidget *parent)
    : QDialog(parent),
      m_controller(new MasterQueryController(this)),
      m_catalogMeterModel(new MeterModel(this)),
      m_portRefreshWatcher(new QFutureWatcher<QList<QSerialPortInfo>>(this)),
      m_darkTheme(true),
      m_portRefreshPending(false),
      m_diCatalogDirty(true),
      m_lastDefaultMeterAddress(),
      m_lastDefaultMeterPassword(),
      m_lastDefaultOperatorCode(),
      m_lastDefaultIncludePrefixFE(false),
      m_pendingHistoryRow(-1),
      m_portCombo(nullptr),
      m_baudRateCombo(nullptr),
      m_dataBitsCombo(nullptr),
      m_parityCombo(nullptr),
      m_refreshPortsButton(nullptr),
      m_connectButton(nullptr),
      m_disconnectButton(nullptr),
      m_connectionStatusLabel(nullptr),
      m_portHintLabel(nullptr),
      m_meterAddressEdit(nullptr),
      m_meterPasswordEdit(nullptr),
      m_operatorCodeEdit(nullptr),
      m_queryAddressButton(nullptr),
      m_queryTypeCombo(nullptr),
      m_includePrefixCheckBox(nullptr),
      m_timeoutSpinBox(nullptr),
      m_writeValueLabel(nullptr),
      m_writeValueEdit(nullptr),
      m_remoteControlTimeLabel(nullptr),
      m_remoteControlTimeEdit(nullptr),
      m_searchEdit(nullptr),
      m_categoryComboBox(nullptr),
      m_freezeRecordLabel(nullptr),
      m_freezeRecordComboBox(nullptr),
      m_filterHintLabel(nullptr),
      m_dataItemList(nullptr),
      m_selectedDiLabel(nullptr),
      m_sendButton(nullptr),
      m_rawHexEdit(nullptr),
      m_rawSendButton(nullptr),
      m_rawClearButton(nullptr),
      m_resultMetaLabel(nullptr),
      m_noticeLabel(nullptr),
      m_requestHexEdit(nullptr),
      m_responseHexEdit(nullptr),
      m_parseResultWidget(nullptr),
      m_historyTable(nullptr),
      m_clearHistoryButton(nullptr)
{
    connect(m_portRefreshWatcher, &QFutureWatcher<QList<QSerialPortInfo>>::finished, this, [this]()
            {
                m_cachedPorts = m_portRefreshWatcher->result();
                refreshPorts();

                if (m_portRefreshPending)
                {
                    m_portRefreshPending = false;
                    requestPortRefresh();
                } });
    ui::hideOnMinimize(this);
    m_catalogMeterModel->initializeDefaultDataItems();
    setupUi();

    // 记录输入框初始内容，后续默认值同步只在用户未改过时生效
    m_lastDefaultMeterAddress = m_meterAddressEdit->text();
    m_lastDefaultMeterPassword = m_meterPasswordEdit->text();
    m_lastDefaultOperatorCode = m_operatorCodeEdit->text();
    m_lastDefaultIncludePrefixFE = m_includePrefixCheckBox->isChecked();

    populateCategories();
    populateDataItems();
    requestPortRefresh();
    applyDarkTheme();

    setWindowTitle(QString::fromUtf8("DLT645 主站查询"));
    setMinimumSize(1180, 760);
    resize(1280, 860);

    connect(m_controller, &MasterQueryController::sessionStateChanged,
            this, &MasterQueryDialog::onSessionStateChanged);
    connect(m_controller, &MasterQueryController::requestStarted,
            this, &MasterQueryDialog::onRequestStarted);
    connect(m_controller, &MasterQueryController::responseReceived,
            this, &MasterQueryDialog::onResponseReceived);
    connect(m_controller, &MasterQueryController::requestFailed,
            this, &MasterQueryDialog::onRequestFailed);
    connect(m_controller, &MasterQueryController::noticeGenerated,
            this, &MasterQueryDialog::onNoticeGenerated);
}

MasterQueryDialog::~MasterQueryDialog()
{
}

void MasterQueryDialog::setUnavailablePorts(const QStringList &ports)
{
    m_unavailablePorts = ports;
    if (!m_portRefreshWatcher->isRunning() || !m_cachedPorts.isEmpty())
    {
        refreshPorts();
    }
}

void MasterQueryDialog::setDefaultMeterAddress(const QString &address)
{
    if (!m_meterAddressEdit)
    {
        return;
    }

    const QString currentText = m_meterAddressEdit->text();
    if ((currentText.isEmpty() || currentText == m_lastDefaultMeterAddress) && currentText != address)
    {
        m_meterAddressEdit->setText(address);
    }
    m_lastDefaultMeterAddress = address;
}

void MasterQueryDialog::setDefaultMeterCredentials(const QString &password, const QString &operatorCode)
{
    if (m_meterPasswordEdit)
    {
        const QString currentPassword = m_meterPasswordEdit->text();
        if ((currentPassword.isEmpty() || currentPassword == m_lastDefaultMeterPassword) && currentPassword != password)
        {
            m_meterPasswordEdit->setText(password);
        }
        m_lastDefaultMeterPassword = password;
    }

    if (m_operatorCodeEdit)
    {
        const QString currentOperatorCode = m_operatorCodeEdit->text();
        if ((currentOperatorCode.isEmpty() || currentOperatorCode == m_lastDefaultOperatorCode) &&
            currentOperatorCode != operatorCode)
        {
            m_operatorCodeEdit->setText(operatorCode);
        }
        m_lastDefaultOperatorCode = operatorCode;
    }
}

void MasterQueryDialog::setDefaultIncludePrefixFE(bool includePrefixFE)
{
    if (!m_includePrefixCheckBox)
    {
        return;
    }

    if (m_includePrefixCheckBox->isChecked() == m_lastDefaultIncludePrefixFE &&
        m_includePrefixCheckBox->isChecked() != includePrefixFE)
    {
        m_includePrefixCheckBox->setChecked(includePrefixFE);
    }
    m_lastDefaultIncludePrefixFE = includePrefixFE;
}

namespace
{
// 主站查询对话框 QSS 模板。占位符由全局调色板（Utils/UiTheme）替换。
// 状态标签使用语义色：connected→success、disconnected→danger、notice→warning。
QString masterQueryStyleTemplate()
{
    return QStringLiteral(R"(
        QDialog {
            background-color: {{windowBg}};
        }

        QGroupBox {
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 8px;
            margin-top: 10px;
            padding-top: 10px;
            font-weight: 600;
        }

        QGroupBox::title {
            subcontrol-origin: margin;
            left: 12px;
            padding: 0 6px;
            color: {{accentTitle}};
        }

        QLabel {
            color: {{text}};
            font-family: "Microsoft YaHei UI";
        }

        QLabel#masterStatusLabel[state="connected"] {
            color: {{success}};
        }

        QLabel#masterStatusLabel[state="disconnected"] {
            color: {{danger}};
        }

        QLabel#masterNoticeLabel {
            color: {{warning}};
        }

        QLineEdit, QListWidget, QComboBox, QSpinBox, QTableWidget, QTextEdit {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            padding: 5px;
        }

        QLineEdit:focus, QListWidget:focus, QComboBox:focus, QSpinBox:focus, QTextEdit:focus {
            border: 1px solid {{accent}};
        }

        QTextEdit#masterRawHexEdit {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            padding: 5px;
        }

        QTextEdit#masterRawHexEdit:focus {
            border: 1px solid {{accent}};
        }

        QLineEdit[readOnly="true"] {
            background-color: {{readonlyBg}};
            color: {{textReadonly}};
        }

        QComboBox QAbstractItemView {
            background-color: {{panelBg}};
            color: {{text}};
            selection-background-color: {{accent}};
        }

        QListWidget::item {
            padding: 6px 4px;
            border-bottom: 1px solid {{gridLine}};
        }

        QListWidget::item:selected {
            background-color: {{accent}};
            color: {{onAccent}};
        }

        QCheckBox {
            color: {{text}};
            spacing: 4px;
        }

        QCheckBox::indicator {
            width: 16px;
            height: 16px;
            border: 1px solid {{border}};
            border-radius: 4px;
            background-color: {{panelBg}};
        }

        QCheckBox::indicator:checked {
            background-color: {{accent}};
            border: 1px solid {{accent}};
        }

        {{buttonBlock}}

        QTableWidget {
            gridline-color: {{gridLine}};
        }

        QHeaderView::section {
            background-color: {{readonlyBg}};
            color: {{text}};
            border: none;
            border-bottom: 1px solid {{border}};
            padding: 6px;
        }
    )");
}
} // namespace

void MasterQueryDialog::applyDarkTheme()
{
    m_darkTheme = true;
    applyTheme(ui::darkPalette());
}

void MasterQueryDialog::applyLightTheme()
{
    m_darkTheme = false;
    applyTheme(ui::lightPalette());
}

void MasterQueryDialog::applyTheme(const ui::ThemePalette &palette)
{
    setStyleSheet(ui::applyThemeTokens(masterQueryStyleTemplate(), palette));
    if (m_categoryComboBox)
    {
        m_categoryComboBox->applyTheme(palette);
    }
    applyTextEditPalette(m_rawHexEdit, palette);

    if (m_parseResultWidget)
    {
        if (m_darkTheme)
        {
            m_parseResultWidget->applyDarkTheme();
        }
        else
        {
            m_parseResultWidget->applyLightTheme();
        }
    }
}

void MasterQueryDialog::onRefreshPortsClicked()
{
    requestPortRefresh();
}

void MasterQueryDialog::onConnectClicked()
{
    const QString portName = currentPortName();
    if (portName.isEmpty())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), QString::fromUtf8("请选择一个串口。"));
        return;
    }

    if (m_unavailablePorts.contains(portName))
    {
        QMessageBox::warning(this,
                             QString::fromUtf8("串口占用"),
                             QString::fromUtf8("该串口当前已被模拟器链路占用，请先关闭模拟器连接。"));
        return;
    }

    if (!m_controller->openPort(currentSerialConfig()))
    {
        QMessageBox::critical(this,
                              QString::fromUtf8("连接失败"),
                              QString::fromUtf8("串口打开失败，请检查端口是否被占用或参数是否正确。"));
    }
}

void MasterQueryDialog::onDisconnectClicked()
{
    m_controller->closePort();
}

void MasterQueryDialog::onQueryTypeChanged(int index)
{
    Q_UNUSED(index);
    populateCategories();
    populateDataItems();
    updateQueryUiState();
}

void MasterQueryDialog::onCategoryChanged(int index)
{
    Q_UNUSED(index);
    updateFreezeRecordSelector();
    populateDataItems();
}

void MasterQueryDialog::onFreezeRecordChanged(int index)
{
    Q_UNUSED(index);
    populateDataItems();
}

void MasterQueryDialog::onSearchTextChanged(const QString &text)
{
    Q_UNUSED(text);
    populateDataItems();
}

void MasterQueryDialog::onCurrentItemChanged(QListWidgetItem *current, QListWidgetItem *previous)
{
    Q_UNUSED(previous);
    if (!current)
    {
        m_selectedDiLabel->setText(m_queryTypeCombo->currentIndex() == 2
                                       ? QString::fromUtf8("当前未选择控制命令")
                                       : QString::fromUtf8("当前未选择数据标识"));
    }
    else
    {
        m_selectedDiLabel->setText(QString::fromUtf8("当前选择：%1").arg(current->text()));
        if (m_queryTypeCombo->currentIndex() == 1)
        {
            const DataItem item = m_catalogMeterModel->getDataItem(selectedDiCode());
            m_writeValueEdit->setText(item.getFormattedValue());
        }
    }
    updateQueryUiState();
}

void MasterQueryDialog::onSendClicked()
{
    if (!m_controller->isConnected())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), QString::fromUtf8("请先连接串口。"));
        return;
    }

    if (selectedDiCode().isEmpty())
    {
        const QString message = m_queryTypeCombo->currentIndex() == 0
                                    ? QString::fromUtf8("请选择要读取的数据标识。")
                                    : (m_queryTypeCombo->currentIndex() == 1
                                           ? QString::fromUtf8("请选择要写入的数据标识。")
                                           : QString::fromUtf8("请选择远程控制命令。"));
        QMessageBox::warning(this, QString::fromUtf8("提示"), message);
        return;
    }

    if (m_queryTypeCombo->currentIndex() == 1 &&
        m_writeValueEdit->text().trimmed().isEmpty())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), QString::fromUtf8("请输入写入值。"));
        return;
    }

    if (m_queryTypeCombo->currentIndex() == 2 &&
        !remoteControlDateTimeFromText(m_remoteControlTimeEdit->text()).isValid())
    {
        QMessageBox::warning(this,
                             QString::fromUtf8("提示"),
                             QString::fromUtf8("命令时间格式必须为 yyyy-MM-dd HH:mm:ss。"));
        return;
    }

    m_noticeLabel->clear();
    m_controller->sendReadRequest(currentRequestSpec());
}

void MasterQueryDialog::onClearHistoryClicked()
{
    m_historyResults.clear();
    m_historyTable->setRowCount(0);
    m_pendingHistoryRow = -1;
    m_requestHexEdit->clear();
    m_responseHexEdit->clear();
    m_resultMetaLabel->clear();
    m_noticeLabel->clear();
    m_parseResultWidget->clearResult();
}

void MasterQueryDialog::onHistorySelectionChanged()
{
    const int row = m_historyTable->currentRow();
    if (row < 0 || row >= m_historyResults.size())
    {
        return;
    }

    displayResult(m_historyResults.at(row));
}

void MasterQueryDialog::onRawSendClicked()
{
    if (!m_controller->isConnected())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), QString::fromUtf8("请先连接串口。"));
        return;
    }

    QString errorMessage;
    const QByteArray rawBytes = normalizedRawHex(m_rawHexEdit->toPlainText(), &errorMessage);
    if (!errorMessage.isEmpty())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), errorMessage);
        return;
    }
    if (rawBytes.isEmpty())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), QString::fromUtf8("请输入要发送的 HEX 报文。"));
        return;
    }

    m_noticeLabel->clear();
    m_controller->sendRawFrame(rawBytes, m_timeoutSpinBox->value());
}

void MasterQueryDialog::onRawClearClicked()
{
    m_rawHexEdit->clear();
}

void MasterQueryDialog::onQueryAddressClicked()
{
    if (!m_controller->isConnected())
    {
        QMessageBox::warning(this, QString::fromUtf8("提示"), QString::fromUtf8("请先连接串口。"));
        return;
    }

    m_noticeLabel->clear();
    m_controller->sendBroadcastReadAddressRequest(m_includePrefixCheckBox->isChecked(), m_timeoutSpinBox->value());
}

void MasterQueryDialog::onSessionStateChanged(bool connected)
{
    applyConnectionUiState(connected);
    if (connected)
    {
        m_noticeLabel->setText(QString::fromUtf8("串口已连接，可以发送查询请求。"));
    }
    else
    {
        m_noticeLabel->setText(QString::fromUtf8("串口未连接。"));
    }
}

void MasterQueryDialog::onRequestStarted(const MasterQueryResult &result)
{
    displayResult(result);
    m_pendingHistoryRow = appendHistoryRow(result);
}

void MasterQueryDialog::onResponseReceived(const MasterQueryResult &result)
{
    displayResult(result);

    // 广播读地址应答携带电表真实地址，回填到电表配置区（联动同步查询组目标地址）
    if (result.requestSpec.broadcastReadAddress && !result.responseMeterAddress.isEmpty())
    {
        m_meterAddressEdit->setText(result.responseMeterAddress);
    }

    if (m_pendingHistoryRow >= 0 && m_pendingHistoryRow < m_historyResults.size())
    {
        m_historyResults[m_pendingHistoryRow] = result;
        updateHistoryRow(m_pendingHistoryRow, result);
        m_historyTable->selectRow(m_pendingHistoryRow);
    }

    m_pendingHistoryRow = -1;
}

void MasterQueryDialog::onRequestFailed(const MasterQueryResult &result)
{
    displayResult(result);

    if (m_pendingHistoryRow >= 0 && m_pendingHistoryRow < m_historyResults.size())
    {
        m_historyResults[m_pendingHistoryRow] = result;
        updateHistoryRow(m_pendingHistoryRow, result);
        m_historyTable->selectRow(m_pendingHistoryRow);
    }
    else
    {
        appendHistoryRow(result);
    }

    m_pendingHistoryRow = -1;
}

void MasterQueryDialog::onNoticeGenerated(const QString &message)
{
    m_noticeLabel->setText(message);
}

void MasterQueryDialog::closeEvent(QCloseEvent *event)
{
    m_controller->closePort();
    emit dialogClosed();
    QDialog::closeEvent(event);
}

void MasterQueryDialog::setupUi()
{
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    mainLayout->setSpacing(10);

    mainLayout->addWidget(setupConnectionGroup());
    mainLayout->addWidget(setupMeterConfigGroup());

    QSplitter *contentSplitter = new QSplitter(Qt::Horizontal, this);
    contentSplitter->setChildrenCollapsible(false);

    QSplitter *rightSplitter = new QSplitter(Qt::Vertical, contentSplitter);
    rightSplitter->setChildrenCollapsible(false);

    QWidget *leftPanel = new QWidget(contentSplitter);
    QVBoxLayout *leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(10);
    leftLayout->addWidget(setupQueryGroup(), 1);
    leftLayout->addWidget(setupRawSendGroup());
    contentSplitter->addWidget(leftPanel);

    rightSplitter->addWidget(setupResultGroup());
    rightSplitter->addWidget(setupHistoryGroup());
    contentSplitter->addWidget(rightSplitter);

    contentSplitter->setStretchFactor(0, 3);
    contentSplitter->setStretchFactor(1, 4);
    contentSplitter->setSizes(QList<int>() << 480 << 700);

    rightSplitter->setStretchFactor(0, 3);
    rightSplitter->setStretchFactor(1, 2);
    rightSplitter->setSizes(QList<int>() << 430 << 290);

    mainLayout->addWidget(contentSplitter, 1);

    applyConnectionUiState(false);
}

QGroupBox *MasterQueryDialog::setupConnectionGroup()
{
#if 1
    QGroupBox *group = new QGroupBox(QStringLiteral("串口连接"), this);
    group->setObjectName(QStringLiteral("masterConnectionGroup"));

    QVBoxLayout *rootLayout = new QVBoxLayout(group);
    rootLayout->setContentsMargins(10, 10, 10, 10);
    rootLayout->setSpacing(8);

    m_portCombo = new QComboBox(group);
    m_portCombo->setMinimumWidth(180);
    m_portCombo->setMaximumWidth(360);

    m_refreshPortsButton = new QPushButton(QStringLiteral("刷新"), group);
    m_refreshPortsButton->setMinimumWidth(72);

    m_baudRateCombo = new QComboBox(group);
    m_baudRateCombo->addItems({QStringLiteral("1200"), QStringLiteral("2400"), QStringLiteral("4800"), QStringLiteral("9600"),
                               QStringLiteral("19200"), QStringLiteral("38400"), QStringLiteral("57600"), QStringLiteral("115200")});
    m_baudRateCombo->setCurrentText(QStringLiteral("2400"));
    m_baudRateCombo->setFixedWidth(110);

    m_dataBitsCombo = new QComboBox(group);
    m_dataBitsCombo->addItems({QStringLiteral("5"), QStringLiteral("6"), QStringLiteral("7"), QStringLiteral("8")});
    m_dataBitsCombo->setCurrentText(QStringLiteral("8"));
    m_dataBitsCombo->setFixedWidth(72);

    m_parityCombo = new QComboBox(group);
    m_parityCombo->addItems({QStringLiteral("None"), QStringLiteral("Odd"), QStringLiteral("Even"), QStringLiteral("Mark"), QStringLiteral("Space")});
    m_parityCombo->setCurrentText(QStringLiteral("Even"));
    m_parityCombo->setFixedWidth(130);

    m_connectionStatusLabel = new QLabel(QStringLiteral("串口未连接"), group);
    m_connectionStatusLabel->setObjectName(QStringLiteral("masterStatusLabel"));
    m_connectionStatusLabel->setProperty("state", QStringLiteral("disconnected"));

    m_portHintLabel = new QLabel(group);
    m_portHintLabel->setWordWrap(true);
    m_portHintLabel->hide();

    m_connectButton = new QPushButton(QStringLiteral("连接"), group);
    m_disconnectButton = new QPushButton(QStringLiteral("断开"), group);

    QWidget *connectionRow = new QWidget(group);
    QHBoxLayout *connectionRowLayout = new QHBoxLayout(connectionRow);
    connectionRowLayout->setContentsMargins(0, 0, 0, 0);
    connectionRowLayout->setSpacing(10);
    connectionRowLayout->addWidget(new QLabel(QStringLiteral("串口"), connectionRow));
    connectionRowLayout->addWidget(m_portCombo, 1);
    connectionRowLayout->addWidget(m_refreshPortsButton);
    connectionRowLayout->addSpacing(12);
    connectionRowLayout->addWidget(new QLabel(QStringLiteral("波特率"), connectionRow));
    connectionRowLayout->addWidget(m_baudRateCombo);
    connectionRowLayout->addSpacing(10);
    connectionRowLayout->addWidget(new QLabel(QStringLiteral("数据位"), connectionRow));
    connectionRowLayout->addWidget(m_dataBitsCombo);
    connectionRowLayout->addSpacing(10);
    connectionRowLayout->addWidget(new QLabel(QStringLiteral("校验位"), connectionRow));
    connectionRowLayout->addWidget(m_parityCombo);
    connectionRowLayout->addSpacing(12);
    connectionRowLayout->addWidget(m_connectionStatusLabel);
    connectionRowLayout->addStretch();
    connectionRowLayout->addWidget(m_connectButton);
    connectionRowLayout->addWidget(m_disconnectButton);
    rootLayout->addWidget(connectionRow);

    connect(m_refreshPortsButton, &QPushButton::clicked, this, &MasterQueryDialog::onRefreshPortsClicked);
    connect(m_connectButton, &QPushButton::clicked, this, &MasterQueryDialog::onConnectClicked);
    connect(m_disconnectButton, &QPushButton::clicked, this, &MasterQueryDialog::onDisconnectClicked);

    return group;
#else
    QGroupBox *group = new QGroupBox(QString::fromUtf8("串口连接"), this);
    group->setObjectName(QStringLiteral("masterConnectionGroup"));
    QVBoxLayout *rootLayout = new QVBoxLayout(group);

    rootLayout->setSpacing(8);

    QGridLayout *gridLayout = new QGridLayout();
    gridLayout->setHorizontalSpacing(10);
    gridLayout->setVerticalSpacing(8);

    QWidget *portRow = new QWidget(group);
    QHBoxLayout *portLayout = new QHBoxLayout(portRow);
    portLayout->setContentsMargins(0, 0, 0, 0);
    m_portCombo = new QComboBox(portRow);
    portLayout->setSpacing(8);
    m_refreshPortsButton = new QPushButton(QString::fromUtf8("刷新"), portRow);
    portLayout->addWidget(m_portCombo, 1);
    m_refreshPortsButton->setMinimumWidth(72);
    portLayout->addWidget(m_refreshPortsButton);
    gridLayout->addWidget(new QLabel(QString::fromUtf8("串口"), group), 0, 0);
    gridLayout->addWidget(portRow, 0, 1, 1, 5);

    m_baudRateCombo = new QComboBox(group);
    m_baudRateCombo->addItems({QStringLiteral("1200"), QStringLiteral("2400"), QStringLiteral("4800"), QStringLiteral("9600"),
                               QStringLiteral("19200"), QStringLiteral("38400"), QStringLiteral("57600"), QStringLiteral("115200")});
    m_baudRateCombo->setCurrentText(QStringLiteral("2400"));
    gridLayout->addWidget(new QLabel(QString::fromUtf8("波特率"), group), 1, 0);
    gridLayout->addWidget(m_baudRateCombo, 0, 7);

    m_dataBitsCombo = new QComboBox(group);
    m_dataBitsCombo->addItems({QStringLiteral("5"), QStringLiteral("6"), QStringLiteral("7"), QStringLiteral("8")});
    m_dataBitsCombo->setCurrentText(QStringLiteral("8"));
    gridLayout->addWidget(new QLabel(QString::fromUtf8("数据位"), group), 1, 2);
    gridLayout->addWidget(m_dataBitsCombo, 0, 9);

    m_parityCombo = new QComboBox(group);
    m_parityCombo->addItems({QStringLiteral("None"), QStringLiteral("Odd"), QStringLiteral("Even"), QStringLiteral("Mark"), QStringLiteral("Space")});
    m_parityCombo->setCurrentText(QStringLiteral("Even"));
    gridLayout->addWidget(new QLabel(QString::fromUtf8("校验位"), group), 1, 4);
    gridLayout->addWidget(m_parityCombo, 1, 1);

    m_stopBitsCombo = new QComboBox(group);
    m_stopBitsCombo->addItems({QStringLiteral("1"), QStringLiteral("1.5"), QStringLiteral("2")});
    gridLayout->addWidget(new QLabel(QString::fromUtf8("停止位"), group), 1, 6);
    gridLayout->addWidget(m_stopBitsCombo, 1, 3);

    m_flowControlCombo = new QComboBox(group);
    m_flowControlCombo->addItems({QStringLiteral("None"), QStringLiteral("Hardware"), QStringLiteral("Software")});
    gridLayout->addWidget(new QLabel(QString::fromUtf8("流控"), group), 1, 8);
    gridLayout->addWidget(m_flowControlCombo, 1, 5);

    gridLayout->setColumnStretch(1, 3);
    gridLayout->setColumnStretch(3, 2);
    gridLayout->setColumnStretch(5, 2);
    gridLayout->setColumnStretch(7, 2);
    gridLayout->setColumnStretch(9, 2);
    gridLayout->setColumnStretch(10, 1);
    rootLayout->addLayout(gridLayout);

    m_connectionStatusLabel = new QLabel(QString::fromUtf8("未连接"), group);
    m_connectionStatusLabel->setObjectName(QStringLiteral("masterStatusLabel"));
    m_connectionStatusLabel->setProperty("state", QStringLiteral("disconnected"));
    gridLayout->addWidget(m_connectionStatusLabel, 1, 10);

    m_portHintLabel = new QLabel(group);
    m_portHintLabel->setWordWrap(true);
    m_portHintLabel->hide();

    QWidget *buttonRow = new QWidget(group);
    QHBoxLayout *buttonLayout = new QHBoxLayout(buttonRow);
    buttonLayout->setContentsMargins(0, 0, 0, 0);
    buttonLayout->setSpacing(8);
    m_connectButton = new QPushButton(QString::fromUtf8("连接"), group);
    m_disconnectButton = new QPushButton(QString::fromUtf8("断开"), group);
    buttonLayout->addWidget(m_connectButton);
    buttonLayout->addWidget(m_disconnectButton);
    gridLayout->addWidget(buttonRow, 1, 11);

    rootLayout->removeItem(gridLayout);

    for (QLabel *label : group->findChildren<QLabel *>(QString(), Qt::FindDirectChildrenOnly))
    {
        if (label != m_connectionStatusLabel && label != m_portHintLabel)
        {
            label->hide();
        }
    }

    QWidget *compactRow1 = new QWidget(group);
    QHBoxLayout *compactRow1Layout = new QHBoxLayout(compactRow1);
    compactRow1Layout->setContentsMargins(0, 0, 0, 0);
    compactRow1Layout->setSpacing(10);
    compactRow1Layout->addWidget(new QLabel(QStringLiteral("串口"), compactRow1));
    compactRow1Layout->addWidget(portRow, 5);
    compactRow1Layout->addWidget(new QLabel(QStringLiteral("波特率"), compactRow1));
    compactRow1Layout->addWidget(m_baudRateCombo, 1);
    compactRow1Layout->addWidget(new QLabel(QStringLiteral("数据位"), compactRow1));
    compactRow1Layout->addWidget(m_dataBitsCombo, 1);
    rootLayout->addWidget(compactRow1);

    QWidget *compactRow2 = new QWidget(group);
    QHBoxLayout *compactRow2Layout = new QHBoxLayout(compactRow2);
    compactRow2Layout->setContentsMargins(0, 0, 0, 0);
    compactRow2Layout->setSpacing(10);
    compactRow2Layout->addWidget(new QLabel(QStringLiteral("校验位"), compactRow2));
    compactRow2Layout->addWidget(m_parityCombo, 1);
    compactRow2Layout->addWidget(new QLabel(QStringLiteral("停止位"), compactRow2));
    compactRow2Layout->addWidget(m_stopBitsCombo, 1);
    compactRow2Layout->addWidget(new QLabel(QStringLiteral("流控"), compactRow2));
    compactRow2Layout->addWidget(m_flowControlCombo, 1);
    compactRow2Layout->addWidget(m_connectionStatusLabel, 1);
    compactRow2Layout->addWidget(buttonRow);
    rootLayout->addWidget(compactRow2);

    delete gridLayout;

    connect(m_refreshPortsButton, &QPushButton::clicked, this, &MasterQueryDialog::onRefreshPortsClicked);
    connect(m_connectButton, &QPushButton::clicked, this, &MasterQueryDialog::onConnectClicked);
    connect(m_disconnectButton, &QPushButton::clicked, this, &MasterQueryDialog::onDisconnectClicked);

    return group;
#endif
}

QGroupBox *MasterQueryDialog::setupMeterConfigGroup()
{
    QGroupBox *group = new QGroupBox(QString::fromUtf8("电表配置"), this);
    group->setObjectName(QStringLiteral("masterMeterConfigGroup"));

    QHBoxLayout *rootLayout = new QHBoxLayout(group);
    rootLayout->setContentsMargins(10, 10, 10, 10);
    rootLayout->setSpacing(10);

    m_meterAddressEdit = new QLineEdit(group);
    m_meterAddressEdit->setPlaceholderText(QString::fromUtf8("12 位电表地址"));
    m_meterAddressEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,12}")), m_meterAddressEdit));
    m_meterAddressEdit->setFixedWidth(140);

    // 密码栏沿用电表配置的 8 位形式：6 位密码 + 2 位权限码。
    // 默认 00000002 表示密码 000000、02 级权限。
    m_meterPasswordEdit = new QLineEdit(group);
    m_meterPasswordEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,8}")), m_meterPasswordEdit));
    m_meterPasswordEdit->setText(QStringLiteral("00000002"));
    m_meterPasswordEdit->setFixedWidth(120);

    // 操作码即操作者代码，8 位数字，默认 8 个零
    m_operatorCodeEdit = new QLineEdit(group);
    m_operatorCodeEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,8}")), m_operatorCodeEdit));
    m_operatorCodeEdit->setText(QStringLiteral("00000000"));
    m_operatorCodeEdit->setFixedWidth(120);

    m_queryAddressButton = new QPushButton(QString::fromUtf8("查询地址"), group);

    rootLayout->addWidget(new QLabel(QString::fromUtf8("地址"), group));
    rootLayout->addWidget(m_meterAddressEdit);
    rootLayout->addSpacing(12);
    rootLayout->addWidget(new QLabel(QString::fromUtf8("密码"), group));
    rootLayout->addWidget(m_meterPasswordEdit);
    rootLayout->addSpacing(10);
    rootLayout->addWidget(new QLabel(QString::fromUtf8("操作码"), group));
    rootLayout->addWidget(m_operatorCodeEdit);
    rootLayout->addStretch();
    rootLayout->addWidget(m_queryAddressButton);

    connect(m_queryAddressButton, &QPushButton::clicked, this, &MasterQueryDialog::onQueryAddressClicked);
    // 地址是查询的唯一目标，变化后刷新发送按钮可用性
    connect(m_meterAddressEdit, &QLineEdit::textChanged, this, [this]()
            { updateQueryUiState(); });
    connect(m_meterPasswordEdit, &QLineEdit::textChanged, this, [this]()
            { updateQueryUiState(); });
    connect(m_operatorCodeEdit, &QLineEdit::textChanged, this, [this]()
            { updateQueryUiState(); });
    return group;
}

QGroupBox *MasterQueryDialog::setupQueryGroup()
{
    QGroupBox *group = new QGroupBox(QString::fromUtf8("查询配置"), this);
    group->setObjectName(QStringLiteral("masterQueryGroup"));
    QVBoxLayout *rootLayout = new QVBoxLayout(group);

    QFormLayout *formLayout = new QFormLayout();
    formLayout->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_queryTypeCombo = new QComboBox(group);
    m_queryTypeCombo->addItems({QString::fromUtf8("读数据"), QString::fromUtf8("写数据"), QString::fromUtf8("远程控制")});
    formLayout->addRow(QString::fromUtf8("查询类型"), m_queryTypeCombo);

    m_includePrefixCheckBox = new QCheckBox(QString::fromUtf8("包含前导 FE"), group);
    formLayout->addRow(QString::fromUtf8("帧选项"), m_includePrefixCheckBox);

    m_timeoutSpinBox = new QSpinBox(group);
    m_timeoutSpinBox->setRange(500, 10000);
    m_timeoutSpinBox->setValue(3000);
    m_timeoutSpinBox->setSuffix(QStringLiteral(" ms"));
    formLayout->addRow(QString::fromUtf8("超时时间"), m_timeoutSpinBox);

    m_writeValueLabel = new QLabel(QString::fromUtf8("写入值"), group);
    m_writeValueEdit = new QLineEdit(group);
    m_writeValueEdit->setPlaceholderText(QString::fromUtf8("填写写入值"));
    m_writeValueLabel->hide();
    m_writeValueEdit->hide();
    formLayout->addRow(m_writeValueLabel, m_writeValueEdit);

    m_remoteControlTimeLabel = new QLabel(QString::fromUtf8("命令时间"), group);
    m_remoteControlTimeEdit = new QLineEdit(group);
    m_remoteControlTimeEdit->setText(QDateTime::currentDateTime().addYears(1).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    m_remoteControlTimeEdit->setPlaceholderText(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_remoteControlTimeLabel->hide();
    m_remoteControlTimeEdit->hide();
    formLayout->addRow(m_remoteControlTimeLabel, m_remoteControlTimeEdit);

    rootLayout->addLayout(formLayout);

    QHBoxLayout *filterLayout = new QHBoxLayout();
    m_searchEdit = new QLineEdit(group);
    m_searchEdit->setPlaceholderText(QString::fromUtf8("搜索 DI 或描述"));
    m_categoryComboBox = new CategoryTreeComboBox(group);
    filterLayout->addWidget(m_searchEdit, 2);
    filterLayout->addWidget(m_categoryComboBox, 1);
    rootLayout->addLayout(filterLayout);

    QHBoxLayout *freezeRecordLayout = new QHBoxLayout();
    m_freezeRecordLabel = new QLabel(QString::fromUtf8("冻结次数"), group);
    m_freezeRecordComboBox = new QComboBox(group);
    freezeRecordLayout->addWidget(m_freezeRecordLabel);
    freezeRecordLayout->addWidget(m_freezeRecordComboBox);
    freezeRecordLayout->addStretch();
    rootLayout->addLayout(freezeRecordLayout);

    m_filterHintLabel = new QLabel(group);
    m_filterHintLabel->setWordWrap(true);
    m_filterHintLabel->setVisible(false);
    rootLayout->addWidget(m_filterHintLabel);

    m_dataItemList = new QListWidget(group);
    rootLayout->addWidget(m_dataItemList, 1);

    QHBoxLayout *footerLayout = new QHBoxLayout();
    m_selectedDiLabel = new QLabel(QString::fromUtf8("当前未选择数据标识"), group);
    m_selectedDiLabel->setWordWrap(true);
    footerLayout->addWidget(m_selectedDiLabel, 1);
    m_sendButton = new QPushButton(QString::fromUtf8("发送读数据"), group);
    footerLayout->addWidget(m_sendButton);
    rootLayout->addLayout(footerLayout);

    connect(m_queryTypeCombo,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            &MasterQueryDialog::onQueryTypeChanged);
    connect(m_categoryComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            &MasterQueryDialog::onCategoryChanged);
    connect(m_freezeRecordComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            &MasterQueryDialog::onFreezeRecordChanged);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &MasterQueryDialog::onSearchTextChanged);
    connect(m_dataItemList, &QListWidget::currentItemChanged, this, &MasterQueryDialog::onCurrentItemChanged);
    connect(m_writeValueEdit, &QLineEdit::textChanged, this, [this](const QString &)
            { updateQueryUiState(); });
    connect(m_remoteControlTimeEdit,
            &QLineEdit::textChanged,
            this,
            [this](const QString &)
            {
                updateQueryUiState();
            });
    connect(m_sendButton, &QPushButton::clicked, this, &MasterQueryDialog::onSendClicked);
    return group;
}

QGroupBox *MasterQueryDialog::setupRawSendGroup()
{
    QGroupBox *group = new QGroupBox(QString::fromUtf8("直接发送 HEX"), this);
    group->setObjectName(QStringLiteral("masterRawSendGroup"));
    QVBoxLayout *rootLayout = new QVBoxLayout(group);

    m_rawHexEdit = new QTextEdit(group);
    m_rawHexEdit->setObjectName(QStringLiteral("masterRawHexEdit"));
    m_rawHexEdit->setPlaceholderText(
        QString::fromUtf8("输入完整 HEX 报文直接发送，无需选择表号与数据标识，支持空格/换行，"
                          "例如 68 57 40 00 16 07 26 68 11 04 33 33 33 33"));
    m_rawHexEdit->setAcceptRichText(false);
    m_rawHexEdit->setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    m_rawHexEdit->setFixedHeight(72);
    rootLayout->addWidget(m_rawHexEdit);

    QHBoxLayout *buttonLayout = new QHBoxLayout();
    m_rawClearButton = new QPushButton(QString::fromUtf8("清空"), group);
    buttonLayout->addWidget(m_rawClearButton);
    buttonLayout->addStretch();
    m_rawSendButton = new QPushButton(QString::fromUtf8("发送 HEX"), group);
    buttonLayout->addWidget(m_rawSendButton);
    rootLayout->addLayout(buttonLayout);

    connect(m_rawClearButton, &QPushButton::clicked, this, &MasterQueryDialog::onRawClearClicked);
    connect(m_rawSendButton, &QPushButton::clicked, this, &MasterQueryDialog::onRawSendClicked);
    return group;
}

QGroupBox *MasterQueryDialog::setupResultGroup()
{
    QGroupBox *group = new QGroupBox(QString::fromUtf8("结果与解析"), this);
    group->setObjectName(QStringLiteral("masterResultGroup"));
    QVBoxLayout *rootLayout = new QVBoxLayout(group);

    m_resultMetaLabel = new QLabel(group);
    m_resultMetaLabel->setWordWrap(true);
    rootLayout->addWidget(m_resultMetaLabel);

    m_noticeLabel = new QLabel(group);
    m_noticeLabel->setObjectName(QStringLiteral("masterNoticeLabel"));
    m_noticeLabel->setWordWrap(true);
    rootLayout->addWidget(m_noticeLabel);

    QFormLayout *hexLayout = new QFormLayout();
    m_requestHexEdit = new QLineEdit(group);
    m_requestHexEdit->setReadOnly(true);
    m_requestHexEdit->setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    hexLayout->addRow(QString::fromUtf8("发送 HEX"), m_requestHexEdit);

    m_responseHexEdit = new QLineEdit(group);
    m_responseHexEdit->setReadOnly(true);
    m_responseHexEdit->setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    hexLayout->addRow(QString::fromUtf8("接收 HEX"), m_responseHexEdit);
    rootLayout->addLayout(hexLayout);

    m_parseResultWidget = new FrameParseResultWidget(group);
    rootLayout->addWidget(m_parseResultWidget, 1);
    return group;
}

QGroupBox *MasterQueryDialog::setupHistoryGroup()
{
    QGroupBox *group = new QGroupBox(QString::fromUtf8("历史记录"), this);
    group->setObjectName(QStringLiteral("masterHistoryGroup"));
    QVBoxLayout *rootLayout = new QVBoxLayout(group);

    QHBoxLayout *toolbarLayout = new QHBoxLayout();
    toolbarLayout->addStretch();
    m_clearHistoryButton = new QPushButton(QString::fromUtf8("清空历史"), group);
    toolbarLayout->addWidget(m_clearHistoryButton);
    rootLayout->addLayout(toolbarLayout);

    m_historyTable = new QTableWidget(group);
    m_historyTable->setColumnCount(5);
    m_historyTable->setHorizontalHeaderLabels({QString::fromUtf8("时间"),
                                               QString::fromUtf8("类型"),
                                               QString::fromUtf8("地址"),
                                               QString::fromUtf8("状态"),
                                               QString::fromUtf8("摘要")});
    m_historyTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_historyTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_historyTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_historyTable->verticalHeader()->setVisible(false);
    m_historyTable->horizontalHeader()->setStretchLastSection(true);
    m_historyTable->setColumnWidth(0, 150);
    m_historyTable->setColumnWidth(1, 90);
    m_historyTable->setColumnWidth(2, 140);
    m_historyTable->setColumnWidth(3, 90);
    rootLayout->addWidget(m_historyTable);

    connect(m_clearHistoryButton, &QPushButton::clicked, this, &MasterQueryDialog::onClearHistoryClicked);
    connect(m_historyTable, &QTableWidget::itemSelectionChanged, this, &MasterQueryDialog::onHistorySelectionChanged);
    return group;
}

void MasterQueryDialog::refreshPorts()
{
    applyPortList(m_cachedPorts);
    m_refreshPortsButton->setEnabled(!m_controller->isConnected());
}

void MasterQueryDialog::requestPortRefresh()
{
    if (m_portRefreshWatcher->isRunning())
    {
        m_portRefreshPending = true;
        return;
    }

    m_portRefreshPending = false;
    m_refreshPortsButton->setEnabled(false);
    m_portRefreshWatcher->setFuture(QtConcurrent::run(&MasterQueryController::getAvailablePorts));
}

void MasterQueryDialog::applyPortList(const QList<QSerialPortInfo> &ports)
{
    const QString selectedPort = currentPortName();

    const QSignalBlocker blocker(m_portCombo);
    m_portCombo->clear();

    QList<QSerialPortInfo> sortedPorts = ports;
    std::sort(sortedPorts.begin(), sortedPorts.end(), [](const QSerialPortInfo &a, const QSerialPortInfo &b) {
        const QString nameA = a.portName();
        const QString nameB = b.portName();

        static const QRegularExpression rx(QStringLiteral("(\\D+)(\\d+)"));
        const QRegularExpressionMatch matchA = rx.match(nameA);
        const QRegularExpressionMatch matchB = rx.match(nameB);

        if (matchA.hasMatch() && matchB.hasMatch())
        {
            const QString prefixA = matchA.captured(1);
            const QString prefixB = matchB.captured(1);
            const int numA = matchA.captured(2).toInt();
            const int numB = matchB.captured(2).toInt();

            if (prefixA == prefixB)
            {
                return numA < numB;
            }
        }

        return nameA < nameB;
    });

    for (const QSerialPortInfo &info : sortedPorts)
    {
        QString text = info.portName();
        if (m_unavailablePorts.contains(info.portName()))
        {
            text += QString::fromUtf8(" (模拟器占用)");
        }
        m_portCombo->addItem(text, info.portName());
    }

    if (!selectedPort.isEmpty())
    {
        const int index = m_portCombo->findData(selectedPort);
        if (index >= 0)
        {
            m_portCombo->setCurrentIndex(index);
        }
    }
    else if (m_portCombo->count() > 0)
    {
        m_portCombo->setCurrentIndex(0);
    }

    if (m_portCombo->count() == 0)
    {
        m_portHintLabel->clear();
    }
    else if (!m_unavailablePorts.isEmpty())
    {
        m_portHintLabel->clear();
    }
    else
    {
        m_portHintLabel->clear();
    }
}

void MasterQueryDialog::populateCategories()
{
    QList<CategoryTreeItem> roots;

    if (m_queryTypeCombo->currentIndex() == 2)
    {
        CategoryTreeItem leaf;
        leaf.label = QStringLiteral("远程控制命令");
        leaf.key = leaf.label;
        roots.append(leaf);
        m_categoryComboBox->setTreeItems(roots);
        updateFreezeRecordSelector();
        return;
    }

    auto appendGroup = [&](const QString &title, const QStringList &keys, bool leafLabelIsKey)
    {
        CategoryTreeItem group;
        group.label = title;
        for (const QString &key : keys)
        {
            CategoryTreeItem leaf;
            leaf.key = key;
            leaf.label = leafLabelIsKey ? key : key.section(QChar('/'), 1);
            group.children.append(leaf);
        }
        roots.append(group);
    };

    auto appendLeaf = [&](const QString &key)
    {
        CategoryTreeItem leaf;
        leaf.key = key;
        leaf.label = key;
        roots.append(leaf);
    };

    appendGroup(QStringLiteral("电能量"), settlementDayCategories(QStringLiteral("电能量")), false);
    appendGroup(QStringLiteral("最大需量及发生时间"),
                settlementDayCategories(QStringLiteral("最大需量及发生时间")),
                false);
    appendLeaf(QStringLiteral("变量"));

    QStringList eventKeys;
    for (const QString &name : eventCategoryNames())
    {
        eventKeys.append(QStringLiteral("事件记录/%1").arg(name));
    }
    appendGroup(QStringLiteral("事件记录"), eventKeys, false);

    QStringList parameterKeys;
    for (const QString &name : parameterCategoryNames())
    {
        parameterKeys.append(QStringLiteral("参变量/%1").arg(name));
    }
    appendGroup(QStringLiteral("参变量"), parameterKeys, false);

    const QStringList freezeKeys = {
        QStringLiteral("定时冻结"),
        QStringLiteral("瞬时冻结"),
        QStringLiteral("时区切换冻结"),
        QStringLiteral("日时段切换冻结"),
        QStringLiteral("整点冻结"),
        QStringLiteral("分时费率切换冻结"),
        QStringLiteral("日冻结"),
        QStringLiteral("阶梯切换冻结")};
    appendGroup(QStringLiteral("冻结"), freezeKeys, true);

    appendLeaf(QStringLiteral("负荷记录"));

    m_categoryComboBox->setTreeItems(roots);
    updateFreezeRecordSelector();
}

void MasterQueryDialog::populateDataItems()
{
    const QSignalBlocker blocker(m_dataItemList);
    m_dataItemList->clear();

    const QString filterText = m_searchEdit->text().trimmed();
    const bool hasFilter = !filterText.isEmpty();
    m_filterHintLabel->setVisible(false);

    if (m_queryTypeCombo->currentIndex() == 2)
    {
        for (const RemoteControlCommandDefinition &definition : remoteControlCommandDefinitions())
        {
            const QString commandCode = QStringLiteral("0x%1")
                                            .arg(definition.command, 2, 16, QChar('0'))
                                            .toUpper()
                                            .replace(QStringLiteral("0X"), QStringLiteral("0x"));
            const QString matchText = QStringLiteral("%1 %2").arg(commandCode, definition.name);
            if (hasFilter && !matchText.contains(filterText, Qt::CaseInsensitive))
            {
                continue;
            }

            QListWidgetItem *listItem = new QListWidgetItem(
                QStringLiteral("%1  |  %2").arg(commandCode, definition.name), m_dataItemList);
            listItem->setData(Qt::UserRole, commandCode);
            listItem->setData(Qt::UserRole + 1, definition.name);
            listItem->setData(Qt::UserRole + 2, QString::fromUtf8("远程控制命令"));
        }

        m_categoryComboBox->setEnabled(false);
        if (m_dataItemList->count() > 0)
        {
            m_dataItemList->setCurrentRow(0);
        }
        else
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前未选择控制命令"));
        }
        updateQueryUiState();
        return;
    }

    ensureDiCatalog();

    const bool writableOnly = (m_queryTypeCombo->currentIndex() == 1);
    int matchedCount = 0;
    if (hasFilter)
    {
        for (const DiCatalogEntry &entry : m_diCatalog)
        {
            if (writableOnly && !entry.isWritable)
            {
                continue;
            }

            if (!entry.matchText.contains(filterText, Qt::CaseInsensitive))
            {
                continue;
            }

            ++matchedCount;
            if (m_dataItemList->count() >= kMaxFilterResultRows)
            {
                continue;
            }

            QListWidgetItem *listItem = new QListWidgetItem(
                QStringLiteral("[%1] %2  |  %3").arg(entry.category, entry.diCode, entry.description), m_dataItemList);
            listItem->setData(Qt::UserRole, entry.diCode);
            listItem->setData(Qt::UserRole + 1, entry.description);
            listItem->setData(Qt::UserRole + 2, entry.category);
        }

        if (matchedCount > kMaxFilterResultRows)
        {
            m_filterHintLabel->setText(
                QString::fromUtf8("匹配 %1 项，仅显示前 %2 项，请输入更精确的关键词。")
                    .arg(matchedCount)
                    .arg(kMaxFilterResultRows));
            m_filterHintLabel->setVisible(true);
        }
    }
    else
    {
        const QString category = m_categoryComboBox->currentText();
        const QString categoryKey = currentDataCategoryKey();
        const bool allFreezeRecords = isFreezeRecordCategoryName(category) &&
                                      m_freezeRecordComboBox &&
                                      m_freezeRecordComboBox->currentText() == QStringLiteral("全部");
        for (const DiCatalogEntry &entry : m_diCatalog)
        {
            if (allFreezeRecords)
            {
                if (!entry.category.startsWith(category + QStringLiteral("/")))
                {
                    continue;
                }
            }
            else if (entry.category != categoryKey)
            {
                continue;
            }

            if (writableOnly && !entry.isWritable)
            {
                continue;
            }

            QListWidgetItem *listItem = new QListWidgetItem(
                QStringLiteral("%1  |  %2").arg(entry.diCode, entry.description), m_dataItemList);
            listItem->setData(Qt::UserRole, entry.diCode);
            listItem->setData(Qt::UserRole + 1, entry.description);
            listItem->setData(Qt::UserRole + 2, entry.category);
        }
    }

    m_categoryComboBox->setEnabled(!hasFilter);
    if (m_freezeRecordComboBox && !m_freezeRecordComboBox->isHidden())
    {
        m_freezeRecordComboBox->setEnabled(!hasFilter);
    }

    if (m_dataItemList->count() > 0)
    {
        m_dataItemList->setCurrentRow(0);
    }
    else
    {
        m_selectedDiLabel->setText(QString::fromUtf8("当前未选择数据标识"));
    }

    updateQueryUiState();
}

void MasterQueryDialog::updateFreezeRecordSelector()
{
    if (!m_freezeRecordLabel || !m_freezeRecordComboBox || !m_categoryComboBox)
    {
        return;
    }

    const QString category = m_categoryComboBox->currentText();
    const bool visible = isFreezeRecordCategoryName(category) && m_queryTypeCombo->currentIndex() != 2;
    m_freezeRecordLabel->setVisible(visible);
    m_freezeRecordComboBox->setVisible(visible);
    if (!visible)
    {
        const QSignalBlocker blocker(m_freezeRecordComboBox);
        m_freezeRecordComboBox->clear();
        return;
    }

    const QString previous = m_freezeRecordComboBox->currentText();
    const QSignalBlocker blocker(m_freezeRecordComboBox);
    m_freezeRecordComboBox->clear();
    m_freezeRecordComboBox->addItem(QStringLiteral("全部"));
    for (int recordIndex = 1; recordIndex <= MeterModel::kFreezeRecordCount; ++recordIndex)
    {
        m_freezeRecordComboBox->addItem(QStringLiteral("上%1次").arg(recordIndex));
    }

    const int previousIndex = m_freezeRecordComboBox->findText(previous);
    m_freezeRecordComboBox->setCurrentIndex(previousIndex >= 0 ? previousIndex : 0);
}

QString MasterQueryDialog::currentDataCategoryKey() const
{
    if (!m_categoryComboBox)
    {
        return QString();
    }

    const QString category = m_categoryComboBox->currentText();
    if (!m_freezeRecordComboBox ||
        m_freezeRecordComboBox->isHidden() ||
        !isFreezeRecordCategoryName(category))
    {
        return category;
    }

    const QString recordLabel = m_freezeRecordComboBox->currentText();
    if (recordLabel.isEmpty() || recordLabel == QStringLiteral("全部"))
    {
        return category;
    }

    return QStringLiteral("%1/%2").arg(category, recordLabel);
}

void MasterQueryDialog::ensureDiCatalog()
{
    if (!m_diCatalogDirty)
    {
        return;
    }

    m_diCatalog.clear();
    m_diCatalogDirty = false;

    // 逐分类取 DI 每次都要扫描全部数据项（近 2 万项），筛选若按键重算会明显卡顿。
    // 这里一次性展开成“分类 + DI”目录并缓存，筛选时只做内存字符串匹配。
    // 写数据模式的“仅可写”过滤在使用处按 isWritable 判断，切换查询类型无需重建目录。
    auto appendCategoryEntries = [&](const QString &categoryKey)
    {
        const QList<QString> diCodes = dataCodesForCategory(categoryKey);
        for (const QString &diCode : diCodes)
        {
            const DataItem item = m_catalogMeterModel->getDataItem(diCode);

            DiCatalogEntry entry;
            entry.diCode = diCode;
            entry.description = item.description.isEmpty() ? QString::fromUtf8("未命名数据项") : item.description;
            entry.category = categoryKey;
            entry.matchText = QStringLiteral("%1 %2").arg(entry.diCode, entry.description);
            entry.isWritable = item.isWritable;
            m_diCatalog.append(entry);
        }
    };

    for (const QString &category : allCategories())
    {
        if (isFreezeRecordCategoryName(category))
        {
            for (int recordIndex = 1; recordIndex <= MeterModel::kFreezeRecordCount; ++recordIndex)
            {
                appendCategoryEntries(QStringLiteral("%1/上%2次").arg(category).arg(recordIndex));
            }
        }
        else
        {
            appendCategoryEntries(category);
        }
    }
}

QList<QString> MasterQueryDialog::allCategories() const
{
    QList<QString> categories;
    categories.append(settlementDayCategories(QStringLiteral("电能量")));
    categories.append(settlementDayCategories(QStringLiteral("最大需量及发生时间")));
    categories.append(QStringLiteral("变量"));

    for (const QString &category : eventCategoryNames())
    {
        categories.append(QStringLiteral("事件记录/%1").arg(category));
    }

    for (const QString &category : parameterCategoryNames())
    {
        categories.append(QStringLiteral("参变量/%1").arg(category));
    }

    categories << QStringLiteral("定时冻结")
               << QStringLiteral("瞬时冻结")
               << QStringLiteral("时区切换冻结")
               << QStringLiteral("日时段切换冻结")
               << QStringLiteral("整点冻结")
               << QStringLiteral("分时费率切换冻结")
               << QStringLiteral("日冻结")
               << QStringLiteral("阶梯切换冻结")
               << QStringLiteral("负荷记录");

    return categories;
}

QList<QString> MasterQueryDialog::dataCodesForCategory(const QString &category) const
{
    const CategorySelection selection = parseCategorySelection(category);
    const QString rootCategory = selection.rootCategory;
    const QString leafCategory = selection.leafCategory;
    const bool hasRootCategory = !leafCategory.isEmpty();

    if (hasRootCategory && isFreezeRecordCategoryName(rootCategory))
    {
        const int recordIndex = freezeRecordIndexFromLabel(leafCategory);
        if (recordIndex > 0)
        {
            return m_catalogMeterModel->getFreezeDataCodes(rootCategory, recordIndex);
        }
    }

    if ((hasRootCategory && rootCategory == QStringLiteral("电能量")) || category == QStringLiteral("当前"))
    {
        const int settlementDay = hasRootCategory ? settlementDayFromCategoryName(leafCategory)
                                                  : settlementDayFromCategoryName(category);
        if (settlementDay == 0)
        {
            return m_catalogMeterModel->getEnergyDataCodes();
        }
        if (settlementDay > 0)
        {
            return m_catalogMeterModel->getSettlementDayEnergyDataCodes(settlementDay);
        }
        return {};
    }

    if ((hasRootCategory && rootCategory == QStringLiteral("最大需量及发生时间")) || category == QStringLiteral("最大需量及发生时间"))
    {
        if (hasRootCategory)
        {
            const int settlementDay = settlementDayFromCategoryName(leafCategory);
            return settlementDay >= 0 ? m_catalogMeterModel->getSettlementDayDemandDataCodes(settlementDay) : QList<QString>();
        }

        QList<QString> codes = m_catalogMeterModel->getDemandDataCodes();
        const QList<QString> maxDemandCodes = m_catalogMeterModel->getMaxDemandDataCodes();
        for (const QString &diCode : maxDemandCodes)
        {
            if (!codes.contains(diCode))
            {
                codes.append(diCode);
            }
        }
        return codes;
    }
    if (category == QStringLiteral("变量"))
    {
        return m_catalogMeterModel->getVariableDataCodes();
    }
    if ((hasRootCategory && rootCategory == QStringLiteral("事件记录")) || category == QStringLiteral("事件记录"))
    {
        const QList<QString> eventCodes = m_catalogMeterModel->getEventDataCodes();
        return hasRootCategory ? filterEventCodesByCategory(m_catalogMeterModel, eventCodes, leafCategory) : eventCodes;
    }
    if ((hasRootCategory && rootCategory == QStringLiteral("参变量")) || category == QStringLiteral("参变量"))
    {
        const QList<QString> parameterCodes = m_catalogMeterModel->getParameterDataCodes();
        return hasRootCategory ? filterParameterCodesByCategory(parameterCodes, leafCategory) : parameterCodes;
    }
    if (category == QStringLiteral("定时冻结") ||
        category == QStringLiteral("瞬时冻结") ||
        category == QStringLiteral("时区切换冻结") ||
        category == QStringLiteral("日时段切换冻结") ||
        category == QStringLiteral("整点冻结") ||
        category == QStringLiteral("分时费率切换冻结") ||
        category == QStringLiteral("日冻结") ||
        category == QStringLiteral("阶梯切换冻结"))
    {
        return m_catalogMeterModel->getFreezeDataCodes(category);
    }
    if (category == QStringLiteral("负荷记录"))
    {
        return m_catalogMeterModel->getLoadRecordDataCodes();
    }

    return {};
}

QString MasterQueryDialog::selectedDiCode() const
{
    QListWidgetItem *item = m_dataItemList->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

QString MasterQueryDialog::selectedDiDescription() const
{
    QListWidgetItem *item = m_dataItemList->currentItem();
    return item ? item->data(Qt::UserRole + 1).toString() : QString();
}

QString MasterQueryDialog::currentPortName() const
{
    return m_portCombo->currentData().toString();
}

MasterSerialConfig MasterQueryDialog::currentSerialConfig() const
{
    MasterSerialConfig config;
    config.portName = currentPortName();
    config.baudRate = m_baudRateCombo->currentText().toInt();
    config.dataBits = dataBitsFromText(m_dataBitsCombo->currentText());
    config.parity = parityFromText(m_parityCombo->currentText());
    config.stopBits = QSerialPort::OneStop;
    config.flowControl = QSerialPort::NoFlowControl;
    return config;
}

MasterRequestSpec MasterQueryDialog::currentRequestSpec() const
{
    MasterRequestSpec spec;
    spec.meterAddress = m_meterAddressEdit->text().trimmed();
    spec.includePrefixFE = m_includePrefixCheckBox->isChecked();
    spec.timeoutMs = m_timeoutSpinBox->value();

    if (m_queryTypeCombo->currentIndex() == 2)
    {
        bool commandOk = false;
        spec.remoteControl = true;
        spec.remoteControlCommand = static_cast<quint8>(selectedDiCode().mid(2).toUInt(&commandOk, 16));
        if (!commandOk)
        {
            spec.remoteControlCommand = 0;
        }

        const QString credentials = m_meterPasswordEdit->text().trimmed();
        spec.remoteControlPassword = credentials.left(6);
        spec.remoteControlPermission = credentials.right(2);
        spec.remoteControlOperatorCode = m_operatorCodeEdit->text().trimmed();
        spec.remoteControlParameters = remoteControlTimeParameters(
            remoteControlDateTimeFromText(m_remoteControlTimeEdit->text()));
    }
    else if (m_queryTypeCombo->currentIndex() == 1)
    {
        spec.writeData = true;
        spec.diCode = selectedDiCode();
        spec.writeValue = m_writeValueEdit->text().trimmed();
        const QString credentials = m_meterPasswordEdit->text().trimmed();
        spec.remoteControlPassword = credentials.left(6);
        spec.remoteControlPermission = credentials.right(2);
        spec.remoteControlOperatorCode = m_operatorCodeEdit->text().trimmed();
    }
    else
    {
        spec.diCode = selectedDiCode();
    }
    return spec;
}

void MasterQueryDialog::applyConnectionUiState(bool connected)
{
    if (!m_connectionStatusLabel ||
        !m_connectButton ||
        !m_disconnectButton ||
        !m_portCombo ||
        !m_baudRateCombo ||
        !m_dataBitsCombo ||
        !m_parityCombo ||
        !m_refreshPortsButton)
    {
        return;
    }
    m_connectionStatusLabel->setText(connected ? QString::fromUtf8("串口已连接") : QString::fromUtf8("串口未连接"));
    m_connectionStatusLabel->setProperty("state", connected ? QStringLiteral("connected") : QStringLiteral("disconnected"));
    style()->unpolish(m_connectionStatusLabel);
    style()->polish(m_connectionStatusLabel);

    m_connectButton->setEnabled(!connected);
    m_disconnectButton->setEnabled(connected);

    m_portCombo->setEnabled(!connected);
    m_baudRateCombo->setEnabled(!connected);
    m_dataBitsCombo->setEnabled(!connected);
    m_parityCombo->setEnabled(!connected);
    m_refreshPortsButton->setEnabled(!connected && !m_portRefreshWatcher->isRunning());

    updateQueryUiState();
}

void MasterQueryDialog::updateQueryUiState()
{
    if (!m_queryTypeCombo ||
        !m_searchEdit ||
        !m_categoryComboBox ||
        !m_dataItemList ||
        !m_sendButton ||
        !m_selectedDiLabel ||
        !m_meterAddressEdit ||
        !m_meterPasswordEdit ||
        !m_operatorCodeEdit ||
        !m_remoteControlTimeLabel ||
        !m_remoteControlTimeEdit)
    {
        return;
    }

    const bool isReadData = (m_queryTypeCombo->currentIndex() == 0);
    const bool isWriteData = (m_queryTypeCombo->currentIndex() == 1);
    const bool isRemoteControl = (m_queryTypeCombo->currentIndex() == 2);
    const bool connected = m_controller->isConnected();

    m_writeValueLabel->setVisible(isWriteData);
    m_writeValueEdit->setVisible(isWriteData);
    m_remoteControlTimeLabel->setVisible(isRemoteControl);
    m_remoteControlTimeEdit->setVisible(isRemoteControl);
    m_searchEdit->setEnabled(true);
    m_searchEdit->setPlaceholderText(isRemoteControl
                                         ? QString::fromUtf8("搜索命令码或命令名称")
                                         : QString::fromUtf8("搜索 DI 或描述"));
    m_categoryComboBox->setEnabled(!isRemoteControl && m_searchEdit->text().trimmed().isEmpty());
    m_dataItemList->setEnabled(true);

    if (isReadData)
    {
        m_sendButton->setText(QString::fromUtf8("发送读数据"));
        if (m_dataItemList->currentItem())
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前选择：%1").arg(m_dataItemList->currentItem()->text()));
        }
        else
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前未选择数据标识"));
        }
    }
    else if (isWriteData)
    {
        m_sendButton->setText(QString::fromUtf8("发送写数据"));
        m_selectedDiLabel->setText(m_dataItemList->currentItem()
                                       ? QString::fromUtf8("当前选择：%1").arg(m_dataItemList->currentItem()->text())
                                       : QString::fromUtf8("当前未选择可写数据标识"));
    }
    else
    {
        m_sendButton->setText(QString::fromUtf8("发送远程控制"));
        if (m_dataItemList->currentItem())
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前选择：%1").arg(m_dataItemList->currentItem()->text()));
        }
        else
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前未选择控制命令"));
        }
    }

    const QString credentials = m_meterPasswordEdit->text().trimmed();
    const bool remoteCredentialsValid = (!isRemoteControl && !isWriteData) ||
                                        (credentials.size() == 8 && m_operatorCodeEdit->text().trimmed().size() == 8);
    const bool remoteTimeValid = !isRemoteControl ||
                                 remoteControlDateTimeFromText(m_remoteControlTimeEdit->text()).isValid();
    const bool writeValueValid = !isWriteData || !m_writeValueEdit->text().trimmed().isEmpty();
    const bool canSend = connected &&
                         ProtocolParser::isValidAddress(m_meterAddressEdit->text().trimmed()) &&
                         !selectedDiCode().isEmpty() &&
                         remoteCredentialsValid &&
                         remoteTimeValid &&
                         writeValueValid &&
                         (m_controller->currentStatus() == MasterQueryStatus::Idle);
    m_sendButton->setEnabled(canSend);

    if (m_rawSendButton)
    {
        m_rawSendButton->setEnabled(connected &&
                                    m_controller->currentStatus() == MasterQueryStatus::Idle);
    }

    if (m_queryAddressButton)
    {
        m_queryAddressButton->setEnabled(connected &&
                                         m_controller->currentStatus() == MasterQueryStatus::Idle);
    }
}

void MasterQueryDialog::displayResult(const MasterQueryResult &result)
{
    const QString timeText = result.timestamp.isValid()
                                 ? result.timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))
                                 : QString::fromUtf8("未记录时间");

    m_resultMetaLabel->setText(QString::fromUtf8("时间：%1\n类型：%2\n目标：%3\n状态：%4")
                                   .arg(timeText,
                                        requestTypeText(result),
                                        requestTargetText(result),
                                        statusText(result.status)));

    m_requestHexEdit->setText(DLT645FrameFormatter::formatHex(result.rawRequest));
    m_responseHexEdit->setText(DLT645FrameFormatter::formatHex(result.rawResponse));

    if (!result.errorText.isEmpty())
    {
        m_noticeLabel->setText(result.errorText);
    }

    if (result.rawResponse.isEmpty())
    {
        m_parseResultWidget->clearResult();
    }
    else
    {
        FrameParseDisplayResult display = (result.status == MasterQueryStatus::Completed)
                                              ? DLT645FrameFormatter::buildParseDisplayResult(result.rawResponse, m_catalogMeterModel)
                                              : DLT645FrameFormatter::buildParseDisplayResult(result.rawResponse, m_catalogMeterModel, false);

        if (!result.errorText.isEmpty())
        {
            display.errorText = result.errorText;
        }

        m_parseResultWidget->setParseResult(display);
    }

    updateQueryUiState();
}

int MasterQueryDialog::appendHistoryRow(const MasterQueryResult &result)
{
    const int row = m_historyTable->rowCount();
    m_historyTable->insertRow(row);
    m_historyResults.append(result);
    updateHistoryRow(row, result);
    return row;
}

void MasterQueryDialog::updateHistoryRow(int row, const MasterQueryResult &result)
{
    if (row < 0)
    {
        return;
    }

    const QString timeText = result.timestamp.isValid()
                                 ? result.timestamp.toString(QStringLiteral("HH:mm:ss.zzz"))
                                 : QString::fromUtf8("--");

    auto setCell = [this, row](int column, const QString &text)
    {
        QTableWidgetItem *item = m_historyTable->item(row, column);
        if (!item)
        {
            item = new QTableWidgetItem();
            m_historyTable->setItem(row, column, item);
        }
        item->setText(text);
    };

    setCell(0, timeText);
    setCell(1, requestTypeText(result));
    setCell(2, requestTargetText(result));
    setCell(3, statusText(result.status));
    setCell(4, requestSummaryText(result));
}

QString MasterQueryDialog::requestTypeText(const MasterQueryResult &result) const
{
    if (result.requestSpec.isRawSendRequest())
    {
        return QString::fromUtf8("直接发送");
    }

    if (result.requestSpec.isRemoteControlRequest())
    {
        return QString::fromUtf8("远程控制");
    }

    if (result.requestSpec.isWriteDataRequest())
    {
        return QString::fromUtf8("写数据");
    }

    return result.requestSpec.isReadAddressRequest()
               ? QString::fromUtf8("读地址")
               : QString::fromUtf8("读数据");
}

QString MasterQueryDialog::requestTargetText(const MasterQueryResult &result) const
{
    if (result.requestSpec.isRawSendRequest())
    {
        return QString::fromUtf8("自定义报文");
    }

    if (result.requestSpec.broadcastReadAddress)
    {
        return QString::fromUtf8("广播查询 (AA)");
    }

    return result.requestSpec.meterAddress.isEmpty()
               ? QString::fromUtf8("未指定")
               : result.requestSpec.meterAddress;
}

QString MasterQueryDialog::requestSummaryText(const MasterQueryResult &result) const
{
    if (result.requestSpec.isRawSendRequest() || result.requestSpec.isReadAddressRequest())
    {
        return resultSummary(result);
    }

    if (result.requestSpec.isRemoteControlRequest())
    {
        QString commandCode = QStringLiteral("0x%1")
                                  .arg(result.requestSpec.remoteControlCommand, 2, 16, QChar('0'))
                                  .toUpper();
        commandCode.replace(QStringLiteral("0X"), QStringLiteral("0x"));
        return QStringLiteral("%1 | %2").arg(commandCode, resultSummary(result));
    }

    QString diSummary;
    if (!result.requestSpec.diCode.isEmpty())
    {
        const DataItem item = m_catalogMeterModel->getDataItem(result.requestSpec.diCode);
        const QString description = item.description.trimmed();
        diSummary = description.isEmpty()
                        ? result.requestSpec.diCode
                        : QStringLiteral("%1 (%2)").arg(description, result.requestSpec.diCode);
        diSummary += QStringLiteral(" | ");
    }

    return diSummary + resultSummary(result);
}

QString MasterQueryDialog::statusText(MasterQueryStatus status) const
{
    switch (status)
    {
    case MasterQueryStatus::Idle:
        return QString::fromUtf8("空闲");
    case MasterQueryStatus::Sending:
        return QString::fromUtf8("发送中");
    case MasterQueryStatus::WaitingResponse:
        return QString::fromUtf8("等待应答");
    case MasterQueryStatus::Completed:
        return QString::fromUtf8("完成");
    case MasterQueryStatus::Timeout:
        return QString::fromUtf8("超时");
    case MasterQueryStatus::Error:
        return QString::fromUtf8("错误");
    }

    return QString::fromUtf8("未知");
}
