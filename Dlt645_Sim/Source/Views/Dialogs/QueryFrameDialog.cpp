#include "QueryFrameDialog.h"

#include "FrameParseDialog.h"
#include "Views/Common/CategoryTreeComboBox.h"
#include "Models/DataItem.h"
#include "Models/MeterModel.h"
#include "Services/ProtocolParser.h"
#include "Utils/DLT645FrameFormatter.h"
#include "Utils/UiTheme.h"
#include "Utils/WindowBehavior.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace
{
    // 筛选结果超过该行数时只渲染前若干项，避免一次性创建上万个列表项。
    constexpr int kMaxFilterResultRows = 500;

    struct CategorySelection
    {
        QString rootCategory;
        QString leafCategory;
    };

    struct EventCategoryDefinition
    {
        QString name;
        QStringList prefixes;
    };

    struct ParameterCategoryDefinition
    {
        QString name;
        QStringList prefixes;
    };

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
        parameters.append(static_cast<char>(0x00)); // N2 保留
        parameters.append(toBcdByte(time.second()));
        parameters.append(toBcdByte(time.minute()));
        parameters.append(toBcdByte(time.hour()));
        parameters.append(toBcdByte(date.day()));
        parameters.append(toBcdByte(date.month()));
        parameters.append(toBcdByte(date.year() % 100));
        return parameters;
    }

    CategorySelection parseCategorySelection(const QString &category)
    {
        const int separatorIndex = category.indexOf('/');
        if (separatorIndex < 0)
        {
            return {category, QString()};
        }

        return {category.left(separatorIndex), category.mid(separatorIndex + 1)};
    }

    int settlementDayFromCategoryName(const QString &categoryName)
    {
        if (categoryName == QStringLiteral("当前"))
        {
            return 0;
        }

        static const QRegularExpression settlementDayPattern(QStringLiteral("^上(\\d+)结算日$"));
        const QRegularExpressionMatch match = settlementDayPattern.match(categoryName);
        if (match.hasMatch())
        {
            return match.captured(1).toInt();
        }

        return -1;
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

    QList<QString> settlementDayCategories(const QString &rootCategory)
    {
        QList<QString> categories;
        categories.reserve(13);
        categories.append(QStringLiteral("%1/当前").arg(rootCategory));
        for (int settlementDay = 1; settlementDay <= 12; ++settlementDay)
        {
            categories.append(QStringLiteral("%1/上%2结算日").arg(rootCategory).arg(settlementDay));
        }

        return categories;
    }

    QStringList eventCategoryNames()
    {
        return {
            QStringLiteral("失压"),
            QStringLiteral("欠压"),
            QStringLiteral("过压"),
            QStringLiteral("断相"),
            QStringLiteral("全失压"),
            QStringLiteral("辅助电源失电"),
            QStringLiteral("电压逆相序"),
            QStringLiteral("电流逆相序"),
            QStringLiteral("电压不平衡"),
            QStringLiteral("电流不平衡"),
            QStringLiteral("失流"),
            QStringLiteral("过流"),
            QStringLiteral("断流"),
            QStringLiteral("潮流反向"),
            QStringLiteral("过载"),
            QStringLiteral("电压合格率"),
            QStringLiteral("掉电"),
            QStringLiteral("需量超限"),
            QStringLiteral("编程记录"),
            QStringLiteral("电表清零"),
            QStringLiteral("需量清零"),
            QStringLiteral("事件清零"),
            QStringLiteral("校时"),
            QStringLiteral("时段表编程"),
            QStringLiteral("时区表编程"),
            QStringLiteral("周休日编程"),
            QStringLiteral("节假日编程"),
            QStringLiteral("有功组合方式编程"),
            QStringLiteral("无功组合方式1编程"),
            QStringLiteral("无功组合方式2编程"),
            QStringLiteral("结算日编程"),
            QStringLiteral("开表盖"),
            QStringLiteral("开端钮盒"),
            QStringLiteral("购电量记录"),
            QStringLiteral("购电金额记录")};
    }

    QList<EventCategoryDefinition> eventCategoryDefinitions()
    {
        return {
            {QStringLiteral("失压"), {QStringLiteral("0x0301")}},
            {QStringLiteral("欠压"), {QStringLiteral("0x0302")}},
            {QStringLiteral("过压"), {QStringLiteral("0x0303")}},
            {QStringLiteral("断相"), {QStringLiteral("0x0304")}},
            {QStringLiteral("全失压"), {QStringLiteral("0x0305")}},
            {QStringLiteral("辅助电源失电"), {QStringLiteral("0x0306")}},
            {QStringLiteral("电压逆相序"), {QStringLiteral("0x0307")}},
            {QStringLiteral("电流逆相序"), {QStringLiteral("0x0308")}},
            {QStringLiteral("电压不平衡"), {QStringLiteral("0x0309")}},
            {QStringLiteral("电流不平衡"), {QStringLiteral("0x030A")}},
            {QStringLiteral("失流"), {QStringLiteral("0x030B")}},
            {QStringLiteral("过流"), {QStringLiteral("0x030C")}},
            {QStringLiteral("断流"), {QStringLiteral("0x030D")}},
            {QStringLiteral("潮流反向"), {QStringLiteral("0x030E")}},
            {QStringLiteral("过载"), {QStringLiteral("0x030F")}},
            {QStringLiteral("电压合格率"), {QStringLiteral("0x0310")}},
            {QStringLiteral("掉电"), {QStringLiteral("0x0311")}},
            {QStringLiteral("需量超限"), {QStringLiteral("0x0312")}},
            {QStringLiteral("编程记录"), {QStringLiteral("0x033000")}},
            {QStringLiteral("电表清零"), {QStringLiteral("0x033001")}},
            {QStringLiteral("需量清零"), {QStringLiteral("0x033002")}},
            {QStringLiteral("事件清零"), {QStringLiteral("0x033003")}},
            {QStringLiteral("校时"), {QStringLiteral("0x033004")}},
            {QStringLiteral("时段表编程"), {QStringLiteral("0x033005")}},
            {QStringLiteral("时区表编程"), {QStringLiteral("0x033006")}},
            {QStringLiteral("周休日编程"), {QStringLiteral("0x033007")}},
            {QStringLiteral("节假日编程"), {QStringLiteral("0x033008")}},
            {QStringLiteral("有功组合方式编程"), {QStringLiteral("0x033009")}},
            {QStringLiteral("无功组合方式1编程"), {QStringLiteral("0x03300A")}},
            {QStringLiteral("无功组合方式2编程"), {QStringLiteral("0x03300B")}},
            {QStringLiteral("结算日编程"), {QStringLiteral("0x03300C")}},
            {QStringLiteral("开表盖"), {QStringLiteral("0x03300D")}},
            {QStringLiteral("开端钮盒"), {QStringLiteral("0x03300E")}},
            {QStringLiteral("购电量记录"), {QStringLiteral("0x0332")}},
            {QStringLiteral("购电金额记录"), {QStringLiteral("0x0333")}}};
    }

    QStringList parameterCategoryNames()
    {
        return {
            QStringLiteral("基本参数"),
            QStringLiteral("第一套时区时段"),
            QStringLiteral("第二套时区时段"),
            QStringLiteral("公共假日"),
            QStringLiteral("显示参数"),
            QStringLiteral("费率电价"),
            QStringLiteral("阶梯电价"),
            QStringLiteral("事件参数"),
            QStringLiteral("厂商信息")};
    }

    QList<ParameterCategoryDefinition> parameterCategoryDefinitions()
    {
        return {
            {QStringLiteral("基本参数"), {QStringLiteral("0x0400"), QStringLiteral("0x1C0104")}},
            {QStringLiteral("第一套时区时段"), {QStringLiteral("0x0401")}},
            {QStringLiteral("第二套时区时段"), {QStringLiteral("0x0402")}},
            {QStringLiteral("公共假日"), {QStringLiteral("0x0403")}},
            {QStringLiteral("显示参数"), {QStringLiteral("0x0404")}},
            {QStringLiteral("费率电价"), {QStringLiteral("0x040501"), QStringLiteral("0x040502")}},
            {QStringLiteral("阶梯电价"), {QStringLiteral("0x040600"), QStringLiteral("0x040601"), QStringLiteral("0x040602"), QStringLiteral("0x040603")}},
            {QStringLiteral("事件参数"), {QStringLiteral("0x0409")}},
            {QStringLiteral("厂商信息"), {QStringLiteral("0x0480")}}};
    }

    QList<QString> filterCodesByPrefixes(const QList<QString> &allCodes, const QStringList &prefixes)
    {
        if (prefixes.isEmpty())
        {
            return allCodes;
        }

        QList<QString> filteredCodes;
        filteredCodes.reserve(allCodes.size());
        for (const QString &diCode : allCodes)
        {
            for (const QString &prefix : prefixes)
            {
                if (diCode.startsWith(prefix))
                {
                    filteredCodes.append(diCode);
                    break;
                }
            }
        }

        return filteredCodes;
    }

    QList<QString> filterEventCodesByCategory(const MeterModel *meterModel, const QList<QString> &allCodes, const QString &categoryName)
    {
        QStringList matchedPrefixes;
        for (const EventCategoryDefinition &definition : eventCategoryDefinitions())
        {
            if (definition.name == categoryName)
            {
                matchedPrefixes = definition.prefixes;
                break;
            }
        }

        QList<QString> filteredCodes = filterCodesByPrefixes(allCodes, matchedPrefixes);
        if (!filteredCodes.isEmpty() || matchedPrefixes.isEmpty() || !meterModel)
        {
            return filteredCodes;
        }

        for (const QString &diCode : allCodes)
        {
            const DataItem dataItem = meterModel->getDataItem(diCode);
            if (dataItem.description.contains(categoryName, Qt::CaseInsensitive))
            {
                filteredCodes.append(diCode);
            }
        }

        return filteredCodes;
    }

    QList<QString> filterParameterCodesByCategory(const QList<QString> &allCodes, const QString &categoryName)
    {
        QStringList matchedPrefixes;
        for (const ParameterCategoryDefinition &definition : parameterCategoryDefinitions())
        {
            if (definition.name == categoryName)
            {
                matchedPrefixes = definition.prefixes;
                break;
            }
        }

        return filterCodesByPrefixes(allCodes, matchedPrefixes);
    }
}

QueryFrameDialog::QueryFrameDialog(QWidget *parent)
    : QDialog(parent),
      m_meterModel(nullptr),
      m_catalogMeterModel(new MeterModel(this)),
      m_frameParseDialog(nullptr),
      m_isDarkTheme(true),
      m_diCatalogDirty(true),
      m_lastDefaultMeterAddress(),
      m_lastDefaultIncludePrefixFE(false),
      m_addressEdit(nullptr),
      m_includePrefixCheckBox(nullptr),
      m_modeComboBox(nullptr),
      m_categoryComboBox(nullptr),
      m_freezeRecordLabel(nullptr),
      m_freezeRecordComboBox(nullptr),
      m_searchEdit(nullptr),
      m_dataItemGroup(nullptr),
      m_dataItemList(nullptr),
      m_selectedDiLabel(nullptr),
      m_writeGroup(nullptr),
      m_writePermissionEdit(nullptr),
      m_writePasswordEdit(nullptr),
      m_writeOperatorCodeEdit(nullptr),
      m_writeValueLabel(nullptr),
      m_writeValueEdit(nullptr),
      m_remoteControlTimeLabel(nullptr),
      m_remoteControlDateTimeEdit(nullptr),
      m_writeHintLabel(nullptr),
      m_spacedHexEdit(nullptr),
      m_compactHexEdit(nullptr),
      m_copySpacedButton(nullptr),
      m_copyCompactButton(nullptr),
      m_parseFrameButton(nullptr),
      m_statusLabel(nullptr)
{
    ui::hideOnMinimize(this);
    m_catalogMeterModel->initializeDefaultDataItems();
    setupUI();
    populateCategories();
    populateDataItems();
    applyDarkTheme();

    setWindowTitle(QString::fromUtf8("DLT645 帧生成"));
    resize(860, 680);
}

QueryFrameDialog::~QueryFrameDialog()
{
}

void QueryFrameDialog::setMeterModel(MeterModel *meterModel)
{
    if (m_meterModel == meterModel)
    {
        // 同一块表重复显示时保留当前分类、搜索和选中项，避免像重新打开界面
        return;
    }

    m_meterModel = meterModel;
    m_diCatalogDirty = true;
    if (m_frameParseDialog)
    {
        m_frameParseDialog->setMeterModel(m_meterModel);
    }

    populateCategories();
    populateDataItems();
}

void QueryFrameDialog::setDefaultMeterAddress(const QString &address)
{
    if (!m_addressEdit)
    {
        return;
    }

    const QString currentText = m_addressEdit->text();
    // 只填充空输入框或仍为上次默认值的内容；用户手输的地址在窗口隐藏/恢复后保留
    if ((currentText.isEmpty() || currentText == m_lastDefaultMeterAddress) && currentText != address)
    {
        m_addressEdit->setText(address);
    }
    m_lastDefaultMeterAddress = address;
}

void QueryFrameDialog::setIncludePrefixFE(bool include)
{
    if (!m_includePrefixCheckBox)
    {
        return;
    }

    // 用户手动改过勾选状态后不再被默认值覆盖
    if (m_includePrefixCheckBox->isChecked() == m_lastDefaultIncludePrefixFE &&
        m_includePrefixCheckBox->isChecked() != include)
    {
        m_includePrefixCheckBox->setChecked(include);
    }
    m_lastDefaultIncludePrefixFE = include;
}

namespace
{
// 查询帧对话框 QSS 模板。占位符由全局调色板（Utils/UiTheme）替换。
QString queryFrameStyleTemplate()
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
        }

        QGroupBox::title {
            subcontrol-origin: margin;
            left: 10px;
            padding: 0 4px;
            color: {{accentTitle}};
        }

        QLabel {
            color: {{text}};
            font-family: "Microsoft YaHei UI";
        }

        QLineEdit, QListWidget, QComboBox, QDateTimeEdit {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            padding: 5px;
        }

        QLineEdit:focus, QListWidget:focus, QComboBox:focus, QDateTimeEdit:focus {
            border: 1px solid {{accent}};
        }

        QListWidget::item {
            padding: 6px 4px;
            border-bottom: 1px solid {{gridLine}};
        }

        QListWidget::item:selected {
            background-color: {{accent}};
            color: {{onAccent}};
        }

        {{buttonBlock}}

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
    )");
}
} // namespace

void QueryFrameDialog::applyDarkTheme()
{
    m_isDarkTheme = true;
    setStyleSheet(ui::applyThemeTokens(queryFrameStyleTemplate(), ui::darkPalette()));
    if (m_categoryComboBox)
    {
        m_categoryComboBox->applyTheme(ui::darkPalette());
    }

    if (m_frameParseDialog)
    {
        m_frameParseDialog->applyDarkTheme();
    }
}

void QueryFrameDialog::applyLightTheme()
{
    m_isDarkTheme = false;
    setStyleSheet(ui::applyThemeTokens(queryFrameStyleTemplate(), ui::lightPalette()));
    if (m_categoryComboBox)
    {
        m_categoryComboBox->applyTheme(ui::lightPalette());
    }

    if (m_frameParseDialog)
    {
        m_frameParseDialog->applyLightTheme();
    }
}

void QueryFrameDialog::onModeChanged(int index)
{
    Q_UNUSED(index);
    m_diCatalogDirty = true;
    populateCategories();
    populateDataItems();
    refreshWriteValueState();
}

void QueryFrameDialog::onCategoryChanged(int index)
{
    Q_UNUSED(index);
    updateFreezeRecordSelector();
    populateDataItems();
}

void QueryFrameDialog::onFreezeRecordChanged(int index)
{
    Q_UNUSED(index);
    populateDataItems();
}

void QueryFrameDialog::onSearchTextChanged(const QString &text)
{
    Q_UNUSED(text);
    populateDataItems();
}

void QueryFrameDialog::onCurrentItemChanged(QListWidgetItem *current, QListWidgetItem *previous)
{
    Q_UNUSED(previous);

    if (!current)
    {
        m_selectedDiLabel->setText(QString::fromUtf8("当前未选择数据标识"));
    }
    else
    {
        const QString matchedCategory = current->data(Qt::UserRole + 2).toString();
        if (!matchedCategory.isEmpty())
        {
            const QSignalBlocker blocker(m_categoryComboBox);
            const int categoryIndex = m_categoryComboBox->findText(matchedCategory);
            if (categoryIndex >= 0)
            {
                m_categoryComboBox->setCurrentIndex(categoryIndex);
            }
        }

        m_selectedDiLabel->setText(QString::fromUtf8("当前选择：%1").arg(current->text()));
    }

    refreshWriteValueState();
    refreshGeneratedFrame();
}

void QueryFrameDialog::onInputChanged()
{
    refreshGeneratedFrame();
}

void QueryFrameDialog::onCopySpacedClicked()
{
    if (!m_spacedHexEdit->text().isEmpty())
    {
        QApplication::clipboard()->setText(m_spacedHexEdit->text());
    }
}

void QueryFrameDialog::onCopyCompactClicked()
{
    if (!m_compactHexEdit->text().isEmpty())
    {
        QApplication::clipboard()->setText(m_compactHexEdit->text());
    }
}

void QueryFrameDialog::onParseFrameClicked()
{
    if (!m_spacedHexEdit->text().isEmpty())
    {
        showFrameParseDialog(m_spacedHexEdit->text());
    }
}

void QueryFrameDialog::closeEvent(QCloseEvent *event)
{
    if (m_frameParseDialog)
    {
        m_frameParseDialog->hide();
    }

    emit dialogClosed();
    QDialog::closeEvent(event);
}

void QueryFrameDialog::setupUI()
{
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    mainLayout->setSpacing(10);

    QGroupBox *configGroup = new QGroupBox(QString::fromUtf8("帧配置"), this);
    QVBoxLayout *configLayout = new QVBoxLayout(configGroup);

    QFormLayout *formLayout = new QFormLayout();
    formLayout->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_addressEdit = new QLineEdit(configGroup);
    m_addressEdit->setPlaceholderText(QString::fromUtf8("请输入 12 位电表号"));
    m_addressEdit->setClearButtonEnabled(true);
    m_addressEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,12}")), m_addressEdit));
    formLayout->addRow(QString::fromUtf8("电表号:"), m_addressEdit);

    m_includePrefixCheckBox = new QCheckBox(QString::fromUtf8("包含前导 FE"), configGroup);
    formLayout->addRow(QString::fromUtf8("帧选项:"), m_includePrefixCheckBox);

    m_modeComboBox = new QComboBox(configGroup);
    m_modeComboBox->addItem(QString::fromUtf8("读数据帧"),
                            static_cast<int>(FrameOperationMode::ReadData));
    m_modeComboBox->addItem(QString::fromUtf8("写数据帧"),
                            static_cast<int>(FrameOperationMode::WriteData));
    m_modeComboBox->addItem(QString::fromUtf8("远程控制帧"),
                            static_cast<int>(FrameOperationMode::RemoteControl));
    formLayout->addRow(QString::fromUtf8("操作类型:"), m_modeComboBox);

    m_searchEdit = new QLineEdit(configGroup);
    m_searchEdit->setPlaceholderText(QString::fromUtf8("全局搜索 DI 或描述，类型将自动匹配"));
    m_searchEdit->setClearButtonEnabled(true);
    formLayout->addRow(QString::fromUtf8("筛选:"), m_searchEdit);

    m_categoryComboBox = new CategoryTreeComboBox(configGroup);
    formLayout->addRow(QString::fromUtf8("数据类型:"), m_categoryComboBox);

    m_freezeRecordLabel = new QLabel(QString::fromUtf8("冻结次数:"), configGroup);
    m_freezeRecordComboBox = new QComboBox(configGroup);
    formLayout->addRow(m_freezeRecordLabel, m_freezeRecordComboBox);

    configLayout->addLayout(formLayout);
    mainLayout->addWidget(configGroup);

    m_dataItemGroup = new QGroupBox(QString::fromUtf8("数据标识"), this);
    QVBoxLayout *dataItemLayout = new QVBoxLayout(m_dataItemGroup);

    m_dataItemList = new QListWidget(m_dataItemGroup);
    m_dataItemList->setSelectionMode(QAbstractItemView::SingleSelection);
    dataItemLayout->addWidget(m_dataItemList);

    m_selectedDiLabel = new QLabel(QString::fromUtf8("当前未选择数据标识"), m_dataItemGroup);
    m_selectedDiLabel->setWordWrap(true);
    dataItemLayout->addWidget(m_selectedDiLabel);

    mainLayout->addWidget(m_dataItemGroup, 1);

    m_writeGroup = new QGroupBox(QString::fromUtf8("写入数据"), this);
    QVBoxLayout *writeLayout = new QVBoxLayout(m_writeGroup);

    QFormLayout *writeFormLayout = new QFormLayout();
    writeFormLayout->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

    m_writePermissionEdit = new QLineEdit(m_writeGroup);
    m_writePermissionEdit->setClearButtonEnabled(true);
    m_writePermissionEdit->setText(QStringLiteral("00"));
    m_writePermissionEdit->setPlaceholderText(QString::fromUtf8("2 位权限码，例如 00"));
    m_writePermissionEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,2}")), m_writePermissionEdit));
    writeFormLayout->addRow(QString::fromUtf8("权限:"), m_writePermissionEdit);

    m_writePasswordEdit = new QLineEdit(m_writeGroup);
    m_writePasswordEdit->setClearButtonEnabled(true);
    m_writePasswordEdit->setText(QStringLiteral("000000"));
    m_writePasswordEdit->setPlaceholderText(QString::fromUtf8("6 位密码，例如 000000"));
    m_writePasswordEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,6}")), m_writePasswordEdit));
    writeFormLayout->addRow(QString::fromUtf8("密码:"), m_writePasswordEdit);

    m_writeOperatorCodeEdit = new QLineEdit(m_writeGroup);
    m_writeOperatorCodeEdit->setClearButtonEnabled(true);
    m_writeOperatorCodeEdit->setText(QStringLiteral("00000000"));
    m_writeOperatorCodeEdit->setPlaceholderText(QString::fromUtf8("8 位操作代码，例如 00000000"));
    m_writeOperatorCodeEdit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("\\d{0,8}")), m_writeOperatorCodeEdit));
    writeFormLayout->addRow(QString::fromUtf8("操作代码:"), m_writeOperatorCodeEdit);

    m_writeValueLabel = new QLabel(QString::fromUtf8("数据:"), m_writeGroup);
    m_writeValueEdit = new QLineEdit(m_writeGroup);
    m_writeValueEdit->setClearButtonEnabled(true);
    m_writeValueEdit->setPlaceholderText(QString::fromUtf8("输入写入数据，非数字字符会自动忽略"));
    writeFormLayout->addRow(m_writeValueLabel, m_writeValueEdit);

    m_remoteControlTimeLabel = new QLabel(QString::fromUtf8("命令时间:"), m_writeGroup);
    m_remoteControlDateTimeEdit = new QDateTimeEdit(QDateTime::currentDateTime(), m_writeGroup);
    m_remoteControlDateTimeEdit->setCalendarPopup(true);
    m_remoteControlDateTimeEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_remoteControlDateTimeEdit->setMinimumDateTime(
        QDateTime(QDate(2000, 1, 1), QTime(0, 0, 0)));
    m_remoteControlDateTimeEdit->setMaximumDateTime(
        QDateTime(QDate(2099, 12, 31), QTime(23, 59, 59)));
    writeFormLayout->addRow(m_remoteControlTimeLabel, m_remoteControlDateTimeEdit);
    writeLayout->addLayout(writeFormLayout);

    m_writeHintLabel = new QLabel(m_writeGroup);
    m_writeHintLabel->setWordWrap(true);
    writeLayout->addWidget(m_writeHintLabel);

    mainLayout->addWidget(m_writeGroup);

    QGroupBox *resultGroup = new QGroupBox(QString::fromUtf8("帧生成结果"), this);
    QVBoxLayout *resultLayout = new QVBoxLayout(resultGroup);

    QHBoxLayout *spacedLayout = new QHBoxLayout();
    QLabel *spacedLabel = new QLabel(QString::fromUtf8("带空格 HEX:"), resultGroup);
    m_spacedHexEdit = new QLineEdit(resultGroup);
    m_spacedHexEdit->setReadOnly(true);
    m_spacedHexEdit->setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    m_copySpacedButton = new QPushButton(QString::fromUtf8("复制"), resultGroup);
    spacedLayout->addWidget(spacedLabel);
    spacedLayout->addWidget(m_spacedHexEdit, 1);
    spacedLayout->addWidget(m_copySpacedButton);
    resultLayout->addLayout(spacedLayout);

    QHBoxLayout *compactLayout = new QHBoxLayout();
    QLabel *compactLabel = new QLabel(QString::fromUtf8("紧凑 HEX:"), resultGroup);
    m_compactHexEdit = new QLineEdit(resultGroup);
    m_compactHexEdit->setReadOnly(true);
    m_compactHexEdit->setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    m_copyCompactButton = new QPushButton(QString::fromUtf8("复制"), resultGroup);
    compactLayout->addWidget(compactLabel);
    compactLayout->addWidget(m_compactHexEdit, 1);
    compactLayout->addWidget(m_copyCompactButton);
    resultLayout->addLayout(compactLayout);

    QHBoxLayout *actionLayout = new QHBoxLayout();
    actionLayout->addStretch();
    m_parseFrameButton = new QPushButton(QString::fromUtf8("解析帧"), resultGroup);
    actionLayout->addWidget(m_parseFrameButton);
    resultLayout->addLayout(actionLayout);

    m_statusLabel = new QLabel(resultGroup);
    m_statusLabel->setWordWrap(true);
    resultLayout->addWidget(m_statusLabel);

    mainLayout->addWidget(resultGroup);

    connect(m_modeComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &QueryFrameDialog::onModeChanged);
    connect(m_categoryComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &QueryFrameDialog::onCategoryChanged);
    connect(m_freezeRecordComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &QueryFrameDialog::onFreezeRecordChanged);
    connect(m_searchEdit, &QLineEdit::textChanged,
            this, &QueryFrameDialog::onSearchTextChanged);
    connect(m_dataItemList, &QListWidget::currentItemChanged,
            this, &QueryFrameDialog::onCurrentItemChanged);
    connect(m_addressEdit, &QLineEdit::textChanged,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_includePrefixCheckBox, &QCheckBox::toggled,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_writePermissionEdit, &QLineEdit::textChanged,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_writePasswordEdit, &QLineEdit::textChanged,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_writeOperatorCodeEdit, &QLineEdit::textChanged,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_writeValueEdit, &QLineEdit::textChanged,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_remoteControlDateTimeEdit, &QDateTimeEdit::dateTimeChanged,
            this, &QueryFrameDialog::onInputChanged);
    connect(m_copySpacedButton, &QPushButton::clicked,
            this, &QueryFrameDialog::onCopySpacedClicked);
    connect(m_copyCompactButton, &QPushButton::clicked,
            this, &QueryFrameDialog::onCopyCompactClicked);
    connect(m_parseFrameButton, &QPushButton::clicked,
            this, &QueryFrameDialog::onParseFrameClicked);

    refreshWriteValueState();
    updateActionButtons();
}

void QueryFrameDialog::populateCategories()
{
    QList<CategoryTreeItem> roots;

    if (isRemoteControlMode())
    {
        CategoryTreeItem leaf;
        leaf.label = QStringLiteral("远程控制命令");
        leaf.key = leaf.label;
        roots.append(leaf);
        m_categoryComboBox->setTreeItems(roots);
        updateFreezeRecordSelector();
        return;
    }

    ensureDiCatalog();

    auto hasCategoryEntries = [&](const QString &categoryKey)
    {
        if (isFreezeRecordCategoryName(categoryKey))
        {
            const QString prefix = categoryKey + QStringLiteral("/");
            for (const DiCatalogEntry &entry : m_diCatalog)
            {
                if (entry.category.startsWith(prefix))
                {
                    return true;
                }
            }
            return false;
        }

        for (const DiCatalogEntry &entry : m_diCatalog)
        {
            if (entry.category == categoryKey)
            {
                return true;
            }
        }
        return false;
    };

    auto appendGroup = [&](const QString &title, const QStringList &keys, bool leafLabelIsKey)
    {
        CategoryTreeItem group;
        group.label = title;
        for (const QString &key : keys)
        {
            if (!hasCategoryEntries(key))
            {
                continue;
            }

            CategoryTreeItem leaf;
            leaf.key = key;
            leaf.label = leafLabelIsKey ? key : key.section(QChar('/'), 1);
            group.children.append(leaf);
        }

        if (!group.children.isEmpty())
        {
            roots.append(group);
        }
    };

    auto appendLeaf = [&](const QString &key)
    {
        if (!hasCategoryEntries(key))
        {
            return;
        }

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
    if (isWriteMode())
    {
        appendLeaf(QStringLiteral("控制命令"));
    }

    m_categoryComboBox->setTreeItems(roots);
    updateFreezeRecordSelector();
}

void QueryFrameDialog::populateDataItems()
{
    const QSignalBlocker blocker(m_dataItemList);
    m_dataItemList->clear();

    const QString filterText = m_searchEdit->text().trimmed();
    const bool hasFilter = !filterText.isEmpty();

    m_dataItemGroup->setTitle(isRemoteControlMode() ? QString::fromUtf8("控制命令")
                                                    : QString::fromUtf8("数据标识"));
    m_searchEdit->setPlaceholderText(
        isRemoteControlMode() ? QString::fromUtf8("搜索命令码或命令名称")
                              : QString::fromUtf8("全局搜索 DI 或描述，类型将自动匹配"));

    if (isRemoteControlMode())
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
                QStringLiteral("%1  |  %2").arg(commandCode, definition.name));
            listItem->setData(Qt::UserRole, commandCode);
            listItem->setData(Qt::UserRole + 1, definition.name);
            listItem->setData(Qt::UserRole + 2, QString::fromUtf8("远程控制命令"));
            m_dataItemList->addItem(listItem);
        }

        m_categoryComboBox->setEnabled(false);
        if (m_dataItemList->count() > 0)
        {
            m_dataItemList->setCurrentRow(0);
            m_selectedDiLabel->setText(
                QString::fromUtf8("当前选择：%1").arg(m_dataItemList->currentItem()->text()));
        }
        else
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前未选择控制命令"));
            m_statusLabel->setText(QString::fromUtf8("未找到匹配的控制命令。"));
        }

        refreshWriteValueState();
        refreshGeneratedFrame();
        return;
    }

    ensureDiCatalog();

    if (hasFilter)
    {
        int matchedCount = 0;
        for (const DiCatalogEntry &entry : m_diCatalog)
        {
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
                QStringLiteral("[%1] %2  |  %3").arg(entry.category, entry.diCode, entry.description));
            listItem->setData(Qt::UserRole, entry.diCode);
            listItem->setData(Qt::UserRole + 1, entry.description);
            listItem->setData(Qt::UserRole + 2, entry.category);
            m_dataItemList->addItem(listItem);
        }

        if (matchedCount > kMaxFilterResultRows)
        {
            m_dataItemGroup->setTitle(
                QString::fromUtf8("数据标识（匹配 %1 项，仅显示前 %2 项）")
                    .arg(matchedCount)
                    .arg(kMaxFilterResultRows));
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

            QListWidgetItem *listItem = new QListWidgetItem(
                QStringLiteral("%1  |  %2").arg(entry.diCode, entry.description));
            listItem->setData(Qt::UserRole, entry.diCode);
            listItem->setData(Qt::UserRole + 1, entry.description);
            listItem->setData(Qt::UserRole + 2, entry.category);
            m_dataItemList->addItem(listItem);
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
        if (QListWidgetItem *currentItem = m_dataItemList->currentItem())
        {
            m_selectedDiLabel->setText(QString::fromUtf8("当前选择：%1").arg(currentItem->text()));
        }
    }
    else
    {
        m_selectedDiLabel->setText(QString::fromUtf8("当前未选择数据标识"));
        if (hasFilter)
        {
            m_statusLabel->setText(QString::fromUtf8("未找到匹配的数据标识。"));
        }
        else if (isWriteMode())
        {
            m_statusLabel->setText(QString::fromUtf8("当前分类下没有可写数据标识。"));
        }
        else
        {
            m_statusLabel->setText(QString::fromUtf8("当前分类下没有可读数据标识。"));
        }
    }

    refreshWriteValueState();
    refreshGeneratedFrame();
}

void QueryFrameDialog::updateFreezeRecordSelector()
{
    if (!m_freezeRecordLabel || !m_freezeRecordComboBox || !m_categoryComboBox)
    {
        return;
    }

    const QString category = m_categoryComboBox->currentText();
    const bool visible = isFreezeRecordCategoryName(category) && !isRemoteControlMode();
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

QString QueryFrameDialog::currentDataCategoryKey() const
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

void QueryFrameDialog::ensureDiCatalog()
{
    if (!m_diCatalogDirty)
    {
        return;
    }

    m_diCatalog.clear();
    m_diCatalogDirty = false;

    const MeterModel *sourceModel = dataSourceModel();
    if (!sourceModel)
    {
        return;
    }

    // 逐分类取 DI 每次都要扫描全部数据项（近 2 万项），筛选若按键重算会明显卡顿。
    // 这里一次性展开成“分类 + DI”目录并缓存，筛选时只做内存字符串匹配。
    auto appendCategoryEntries = [&](const QString &categoryKey)
    {
        const QList<QString> diCodes = dataCodesForCategory(categoryKey);
        for (const QString &diCode : diCodes)
        {
            const DataItem item = sourceModel->getDataItemRaw(diCode);
            if (!supportsCurrentMode(item))
            {
                continue;
            }

            DiCatalogEntry entry;
            entry.diCode = diCode;
            entry.description = item.description.isEmpty() ? QString::fromUtf8("未命名数据项") : item.description;
            entry.category = categoryKey;
            entry.matchText = QStringLiteral("%1 %2").arg(entry.diCode, entry.description);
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

void QueryFrameDialog::refreshGeneratedFrame()
{
    const QString address = m_addressEdit->text().trimmed();
    const QString diCode = selectedDiCode();
    const bool includePrefixFE = m_includePrefixCheckBox->isChecked();

    m_spacedHexEdit->clear();
    m_compactHexEdit->clear();

    if (address.isEmpty())
    {
        m_statusLabel->setText(QString::fromUtf8("请输入 12 位电表号后生成帧。"));
        updateActionButtons();
        return;
    }

    if (!ProtocolParser::isValidAddress(address))
    {
        m_statusLabel->setText(QString::fromUtf8("电表号必须是 12 位数字。"));
        updateActionButtons();
        return;
    }

    if (diCode.isEmpty())
    {
        m_statusLabel->setText(isRemoteControlMode()
                                   ? QString::fromUtf8("请选择一个远程控制命令。")
                                   : QString::fromUtf8("请选择一个数据标识。"));
        updateActionButtons();
        return;
    }

    ProtocolParser parser(m_meterModel ? m_meterModel : m_catalogMeterModel);
    ProtocolFrame frame;

    if (isWriteMode() || isRemoteControlMode())
    {
        const QString permission = m_writePermissionEdit->text().trimmed();
        const QString password = m_writePasswordEdit->text().trimmed();
        const QString operatorCode = m_writeOperatorCodeEdit->text().trimmed();
        const QString writeValue = m_writeValueEdit->text().trimmed();
        if (permission.length() != 2)
        {
            m_statusLabel->setText(QString::fromUtf8("请输入 2 位权限码后生成帧。"));
            updateActionButtons();
            return;
        }

        if (password.length() != 6)
        {
            m_statusLabel->setText(QString::fromUtf8("请输入 6 位密码后生成帧。"));
            updateActionButtons();
            return;
        }

        if (operatorCode.length() != 8)
        {
            m_statusLabel->setText(QString::fromUtf8("请输入 8 位操作代码后生成帧。"));
            updateActionButtons();
            return;
        }

        if (isWriteMode() && writeValue.isEmpty())
        {
            m_statusLabel->setText(QString::fromUtf8("请输入数据后生成写数据帧。"));
            updateActionButtons();
            return;
        }

        if (isRemoteControlMode())
        {
            bool commandOk = false;
            const quint8 command = static_cast<quint8>(diCode.mid(2).toUInt(&commandOk, 16));
            if (!commandOk)
            {
                m_statusLabel->setText(QString::fromUtf8("远程控制命令码无效。"));
                updateActionButtons();
                return;
            }

            frame = parser.buildRemoteControlRequest(
                ProtocolParser::addressToBytes(address),
                command,
                remoteControlTimeParameters(m_remoteControlDateTimeEdit->dateTime()),
                permission,
                password,
                operatorCode,
                includePrefixFE);
        }
        else
        {
            frame = parser.buildWriteRequest(ProtocolParser::addressToBytes(address),
                                             diCode,
                                             QVariant(writeValue),
                                             permission,
                                             password,
                                             operatorCode,
                                             includePrefixFE);
        }
    }
    else
    {
        frame = parser.buildReadRequest(ProtocolParser::addressToBytes(address), diCode, includePrefixFE);
    }

    const QByteArray rawFrame = ProtocolParser::frameToRawBytes(frame, includePrefixFE);
    m_spacedHexEdit->setText(DLT645FrameFormatter::formatHex(rawFrame, true));
    m_compactHexEdit->setText(DLT645FrameFormatter::formatHex(rawFrame, false));

    if (isRemoteControlMode())
    {
        m_statusLabel->setText(
            QString::fromUtf8("已生成远程控制帧：%1").arg(selectedDiDescription()));
    }
    else if (isWriteMode())
    {
        m_statusLabel->setText(QString::fromUtf8("已生成写数据帧：%1").arg(selectedDiDescription()));
    }
    else
    {
        m_statusLabel->setText(QString::fromUtf8("已生成读数据帧：%1").arg(selectedDiDescription()));
    }

    updateActionButtons();
}

void QueryFrameDialog::refreshWriteValueState()
{
    const bool writeMode = isWriteMode();
    const bool remoteControlMode = isRemoteControlMode();
    const bool protectedOperation = writeMode || remoteControlMode;
    const QString currentDiCode = selectedDiCode();

    m_writeGroup->setVisible(protectedOperation);
    m_writeGroup->setTitle(remoteControlMode ? QString::fromUtf8("远程控制参数")
                                             : QString::fromUtf8("写入数据"));
    m_writePermissionEdit->setEnabled(protectedOperation);
    m_writePasswordEdit->setEnabled(protectedOperation);
    m_writeOperatorCodeEdit->setEnabled(protectedOperation);
    m_writeValueLabel->setVisible(!remoteControlMode);
    m_writeValueEdit->setVisible(!remoteControlMode);
    m_writeValueEdit->setEnabled(writeMode && !currentDiCode.isEmpty());
    m_remoteControlTimeLabel->setVisible(remoteControlMode);
    m_remoteControlDateTimeEdit->setVisible(remoteControlMode);
    m_remoteControlDateTimeEdit->setEnabled(remoteControlMode && !currentDiCode.isEmpty());

    if (remoteControlMode)
    {
        if (currentDiCode.isEmpty())
        {
            m_writeHintLabel->setText(QString::fromUtf8("请选择远程控制命令。"));
            return;
        }

        m_writeHintLabel->setText(
            QString::fromUtf8("命令时间将编码为 N2=00，N3~N8=秒、分、时、日、月、年（BCD）。"));
        return;
    }

    m_writeValueLabel->setText(QString::fromUtf8("数据:"));
    m_writeValueEdit->setPlaceholderText(QString::fromUtf8("输入写入数据，非数字字符会自动忽略"));

    if (!writeMode)
    {
        m_writeHintLabel->clear();
        m_writeValueEdit->setProperty("diCode", QString());
        return;
    }

    if (currentDiCode.isEmpty())
    {
        m_writeHintLabel->setText(QString::fromUtf8("选择可写 DI 后，会自动带出当前值和格式提示。"));
        m_writeValueEdit->clear();
        m_writeValueEdit->setProperty("diCode", QString());
        return;
    }

    const QString defaultValue = selectedDiDefaultValue();
    if (m_writeValueEdit->property("diCode").toString() != currentDiCode)
    {
        m_writeValueEdit->setText(defaultValue);
        m_writeValueEdit->setProperty("diCode", currentDiCode);
    }

    const DataItem item = dataSourceModel()->getDataItem(currentDiCode);
    const QString unitText = item.unit.isEmpty() ? QString::fromUtf8("-") : item.unit;
    const QString formatText = item.format.isEmpty() ? QString::fromUtf8("-") : item.format;
    m_writeHintLabel->setText(QString::fromUtf8("当前值：%1    单位：%2    格式：%3")
                                  .arg(defaultValue.isEmpty() ? QString::fromUtf8("-") : defaultValue,
                                       unitText,
                                       formatText));
}

void QueryFrameDialog::updateActionButtons()
{
    const bool hasFrame = !m_spacedHexEdit->text().isEmpty();
    m_copySpacedButton->setEnabled(hasFrame);
    m_copyCompactButton->setEnabled(!m_compactHexEdit->text().isEmpty());
    m_parseFrameButton->setEnabled(hasFrame);
}

QList<QString> QueryFrameDialog::allCategories() const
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

    if (isWriteMode())
    {
        categories.append(QStringLiteral("控制命令"));
    }

    return categories;
}

QList<QString> QueryFrameDialog::dataCodesForCategory(const QString &category) const
{
    const MeterModel *sourceModel = dataSourceModel();
    if (!sourceModel)
    {
        return {};
    }

    const CategorySelection selection = parseCategorySelection(category);
    const QString rootCategory = selection.rootCategory;
    const QString leafCategory = selection.leafCategory;
    const bool hasRootCategory = !leafCategory.isEmpty();

    if (hasRootCategory && isFreezeRecordCategoryName(rootCategory))
    {
        const int recordIndex = freezeRecordIndexFromLabel(leafCategory);
        if (recordIndex > 0)
        {
            return sourceModel->getFreezeDataCodes(rootCategory, recordIndex);
        }
    }

    if ((hasRootCategory && rootCategory == QStringLiteral("电能量")) || category == QStringLiteral("当前"))
    {
        const int settlementDay = hasRootCategory ? settlementDayFromCategoryName(leafCategory)
                                                  : settlementDayFromCategoryName(category);
        if (settlementDay == 0)
        {
            return sourceModel->getEnergyDataCodes();
        }
        if (settlementDay > 0)
        {
            return sourceModel->getSettlementDayEnergyDataCodes(settlementDay);
        }
        return {};
    }

    if ((hasRootCategory && rootCategory == QStringLiteral("最大需量及发生时间")) || category == QStringLiteral("最大需量及发生时间"))
    {
        if (hasRootCategory)
        {
            const int settlementDay = settlementDayFromCategoryName(leafCategory);
            return settlementDay >= 0 ? sourceModel->getSettlementDayDemandDataCodes(settlementDay) : QList<QString>();
        }

        QList<QString> codes = sourceModel->getDemandDataCodes();
        const QList<QString> maxDemandCodes = sourceModel->getMaxDemandDataCodes();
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
        return sourceModel->getVariableDataCodes();
    }
    if ((hasRootCategory && rootCategory == QStringLiteral("事件记录")) || category == QStringLiteral("事件记录"))
    {
        const QList<QString> eventCodes = sourceModel->getEventDataCodes();
        return hasRootCategory ? filterEventCodesByCategory(sourceModel, eventCodes, leafCategory) : eventCodes;
    }
    if ((hasRootCategory && rootCategory == QStringLiteral("参变量")) || category == QStringLiteral("参变量"))
    {
        const QList<QString> parameterCodes = sourceModel->getParameterDataCodes();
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
        return sourceModel->getFreezeDataCodes(category);
    }
    if (category == QStringLiteral("负荷记录"))
    {
        return sourceModel->getLoadRecordDataCodes();
    }
    if (category == QStringLiteral("控制命令"))
    {
        QList<QString> codes;
        const QList<DataItem> allItems = sourceModel->getAllDataItems();
        for (const DataItem &item : allItems)
        {
            if (item.diCode.startsWith(QStringLiteral("0x06")))
            {
                codes.append(item.diCode);
            }
        }
        return codes;
    }

    return {};
}

const MeterModel *QueryFrameDialog::dataSourceModel() const
{
    return m_meterModel ? m_meterModel : m_catalogMeterModel;
}

QueryFrameDialog::FrameOperationMode QueryFrameDialog::currentOperationMode() const
{
    if (!m_modeComboBox)
    {
        return FrameOperationMode::ReadData;
    }

    return static_cast<FrameOperationMode>(m_modeComboBox->currentData().toInt());
}

bool QueryFrameDialog::isWriteMode() const
{
    return currentOperationMode() == FrameOperationMode::WriteData;
}

bool QueryFrameDialog::isRemoteControlMode() const
{
    return currentOperationMode() == FrameOperationMode::RemoteControl;
}

bool QueryFrameDialog::supportsCurrentMode(const DataItem &item) const
{
    return isWriteMode() ? item.isWritable : true;
}

QString QueryFrameDialog::selectedDiCode() const
{
    QListWidgetItem *item = m_dataItemList->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

QString QueryFrameDialog::selectedDiDescription() const
{
    QListWidgetItem *item = m_dataItemList->currentItem();
    return item ? item->data(Qt::UserRole + 1).toString() : QString();
}

QString QueryFrameDialog::selectedDiDefaultValue() const
{
    const QString diCode = selectedDiCode();
    if (diCode.isEmpty())
    {
        return QString();
    }

    const DataItem item = dataSourceModel()->getDataItem(diCode);
    const QString formattedValue = item.getFormattedValue().trimmed();
    if (!formattedValue.isEmpty())
    {
        return formattedValue;
    }

    return item.value.toString().trimmed();
}

void QueryFrameDialog::showFrameParseDialog(const QString &frameHex)
{
    if (!m_frameParseDialog)
    {
        m_frameParseDialog = new FrameParseDialog(this);
        m_frameParseDialog->setMeterModel(m_meterModel);
    }

    if (m_isDarkTheme)
    {
        m_frameParseDialog->applyDarkTheme();
    }
    else
    {
        m_frameParseDialog->applyLightTheme();
    }

    m_frameParseDialog->setMeterModel(m_meterModel);
    m_frameParseDialog->setFrameHex(frameHex);
    m_frameParseDialog->show();
    m_frameParseDialog->raise();
    m_frameParseDialog->activateWindow();
}
