#include "RateScheduleConfigDialog.h"

#include "Services/RateScheduleFrameBuilder.h"
#include "Utils/UiTheme.h"
#include "Utils/WindowBehavior.h"
#include "Views/Dialogs/FrameParseDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimeEdit>
#include <QVBoxLayout>

namespace
{
    RateScheduleConfig documentExampleConfig()
    {
        RateScheduleConfig config;
        config.yearZoneCount = 7;
        config.dayScheduleTableCount = 4;
        config.dayScheduleCount = 11;
        config.rateCount = 5;

        auto addZone = [&config](int month, int day, int scheduleTable)
        {
            RateScheduleYearZoneEntry entry;
            entry.month = month;
            entry.day = day;
            entry.scheduleTable = scheduleTable;
            config.yearZones.append(entry);
        };
        addZone(1, 1, 4);
        addZone(2, 1, 1);
        addZone(5, 1, 2);
        addZone(7, 1, 3);
        addZone(8, 1, 2);
        addZone(9, 1, 1);
        addZone(11, 1, 4);

        auto addTable = [&config](const QStringList &codes)
        {
            QList<RateScheduleDaySlot> tableSlots;
            for (const QString &code : codes)
            {
                RateScheduleDaySlot slot;
                slot.hour = code.mid(0, 2).toInt();
                slot.minute = code.mid(2, 2).toInt();
                slot.rate = code.mid(4, 2).toInt();
                tableSlots.append(slot);
            }
            config.daySchedules.append(tableSlots);
        };
        addTable({"000003", "040004", "080002", "110003", "130004", "170003",
                  "190002", "190002", "190002", "190002", "190002"});
        addTable({"000003", "040004", "080002", "110003", "130004", "140005",
                  "160004", "170003", "190002", "190002", "190002"});
        addTable({"000003", "040004", "080002", "110003", "130004", "140005",
                  "160004", "170003", "190002", "210001", "230002"});
        addTable({"000003", "040004", "080002", "110003", "130004", "170003",
                  "190001", "210002", "210002", "210002", "210002"});
        return config;
    }

    QList<RateScheduleDaySlot> defaultDaySlots(int slotCount)
    {
        QList<RateScheduleDaySlot> result;
        for (int i = 0; i < slotCount; ++i)
        {
            RateScheduleDaySlot slot;
            slot.hour = qMin(23, (i * 24) / qMax(1, slotCount));
            slot.minute = 0;
            slot.rate = 1;
            result.append(slot);
        }
        return result;
    }

    QString rateScheduleStyleTemplate()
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
        }

        QLineEdit, QComboBox, QSpinBox, QTimeEdit {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            padding: 4px 6px;
        }

        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QTimeEdit:focus {
            border: 1px solid {{accent}};
        }

        QComboBox QAbstractItemView {
            background-color: {{panelBg}};
            color: {{text}};
            selection-background-color: {{accent}};
        }

        QPushButton {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            padding: 5px 12px;
        }

        QPushButton:hover {
            background-color: {{panelHover}};
        }

        QPushButton:disabled {
            color: {{textMuted}};
        }

        QCheckBox {
            color: {{text}};
            spacing: 4px;
        }

        QTableWidget {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            gridline-color: {{gridLine}};
        }

        QPlainTextEdit {
            background-color: {{panelBg}};
            color: {{text}};
            border: 1px solid {{border}};
            border-radius: 4px;
            padding: 4px;
            selection-background-color: {{accent}};
            selection-color: {{onAccent}};
        }

        QTableWidget::item {
            padding: 3px;
        }

        QTableWidget::item:selected {
            background-color: {{accent}};
            color: {{onAccent}};
        }

        QHeaderView::section {
            background-color: {{panelBg}};
            color: {{text}};
            padding: 4px;
            border: none;
            border-bottom: 1px solid {{border}};
        }

        QTabWidget::pane {
            border: 1px solid {{border}};
            border-radius: 4px;
        }

        QTabBar::tab {
            background-color: {{panelBg}};
            color: {{text}};
            padding: 5px 10px;
            border: 1px solid {{border}};
            border-bottom: none;
        }

        QTabBar::tab:selected {
            background-color: {{accent}};
            color: {{onAccent}};
        }
    )");
    }
}

RateScheduleConfigDialog::RateScheduleConfigDialog(QWidget *parent)
    : QDialog(parent),
      m_addressEdit(nullptr),
      m_permissionEdit(nullptr),
      m_passwordEdit(nullptr),
      m_operatorCodeEdit(nullptr),
      m_includePrefixFECheckBox(nullptr),
      m_setComboBox(nullptr),
      m_yearZoneCountSpin(nullptr),
      m_dayScheduleTableCountSpin(nullptr),
      m_dayScheduleCountSpin(nullptr),
      m_rateCountSpin(nullptr),
      m_yearZoneTable(nullptr),
      m_dayScheduleTabWidget(nullptr),
      m_statusLabel(nullptr),
      m_frameTable(nullptr),
      m_jsonEdit(nullptr),
      m_displayFormatCombo(nullptr),
      m_copySelectedButton(nullptr),
      m_copyAllButton(nullptr),
      m_copyJsonButton(nullptr),
      m_parseSelectedButton(nullptr),
      m_config(documentExampleConfig()),
      m_lastDefaultIncludePrefixFE(false),
      m_isDarkTheme(true),
      m_updatingEditors(false),
      m_frameParseDialog(nullptr)
{
    ui::hideOnMinimize(this);
    setupUI();
    applyTheme();
    m_updatingEditors = true;
    rebuildYearZoneTable();
    rebuildDayScheduleTabs();
    m_updatingEditors = false;
    refreshFrames();

    m_lastDefaultAddress = m_addressEdit->text().trimmed();
    m_lastDefaultPassword = m_passwordEdit->text().trimmed();
    m_lastDefaultOperatorCode = m_operatorCodeEdit->text().trimmed();
    m_lastDefaultIncludePrefixFE = m_includePrefixFECheckBox->isChecked();

    setWindowTitle(QStringLiteral("费率时段配置"));
    setMinimumSize(1320, 760);
    resize(1460, 900);
}

RateScheduleConfigDialog::~RateScheduleConfigDialog()
{
}

void RateScheduleConfigDialog::setupUI()
{
    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    mainLayout->setSpacing(10);

    mainLayout->addWidget(setupTargetGroup());

    QHBoxLayout *contentLayout = new QHBoxLayout();
    contentLayout->setSpacing(10);
    contentLayout->addWidget(setupConfigGroup(), 1);
    contentLayout->addWidget(setupResultGroup(), 1);
    mainLayout->addLayout(contentLayout, 1);
}

QWidget *RateScheduleConfigDialog::setupTargetGroup()
{
    QGroupBox *group = new QGroupBox(QStringLiteral("目标电表与写帧参数"), this);
    QHBoxLayout *layout = new QHBoxLayout(group);
    layout->setSpacing(8);
    layout->setContentsMargins(10, 12, 10, 10);

    auto addField = [&layout, group](const QString &labelText, QLineEdit *edit, int maxLength)
    {
        layout->addWidget(new QLabel(labelText, group));
        edit->setClearButtonEnabled(true);
        edit->setValidator(new QRegularExpressionValidator(
            QRegularExpression(QStringLiteral("\\d{0,%1}").arg(maxLength)), edit));
        edit->setMaximumWidth(60 + maxLength * 8);
        layout->addWidget(edit);
    };

    m_addressEdit = new QLineEdit(group);
    m_addressEdit->setPlaceholderText(QStringLiteral("12 位电表地址"));
    addField(QStringLiteral("地址:"), m_addressEdit, 12);

    m_permissionEdit = new QLineEdit(group);
    m_permissionEdit->setText(QStringLiteral("02"));
    addField(QStringLiteral("权限:"), m_permissionEdit, 2);

    m_passwordEdit = new QLineEdit(group);
    m_passwordEdit->setText(QStringLiteral("000000"));
    addField(QStringLiteral("密码:"), m_passwordEdit, 6);

    m_operatorCodeEdit = new QLineEdit(group);
    m_operatorCodeEdit->setText(QStringLiteral("00000000"));
    addField(QStringLiteral("操作代码:"), m_operatorCodeEdit, 8);

    layout->addWidget(new QLabel(QStringLiteral("套别:"), group));
    m_setComboBox = new QComboBox(group);
    m_setComboBox->addItems({QStringLiteral("第一套"), QStringLiteral("第二套")});
    layout->addWidget(m_setComboBox);

    m_includePrefixFECheckBox = new QCheckBox(QStringLiteral("前导 FE"), group);
    layout->addWidget(m_includePrefixFECheckBox);
    layout->addStretch();

    connect(m_addressEdit, &QLineEdit::textChanged, this, &RateScheduleConfigDialog::onEditorChanged);
    connect(m_permissionEdit, &QLineEdit::textChanged, this, &RateScheduleConfigDialog::onEditorChanged);
    connect(m_passwordEdit, &QLineEdit::textChanged, this, &RateScheduleConfigDialog::onEditorChanged);
    connect(m_operatorCodeEdit, &QLineEdit::textChanged, this, &RateScheduleConfigDialog::onEditorChanged);
    connect(m_setComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &RateScheduleConfigDialog::onEditorChanged);
    connect(m_includePrefixFECheckBox, &QCheckBox::toggled, this, &RateScheduleConfigDialog::onEditorChanged);

    return group;
}

QWidget *RateScheduleConfigDialog::setupConfigGroup()
{
    QGroupBox *group = new QGroupBox(QStringLiteral("费率时段参数"), this);
    QVBoxLayout *layout = new QVBoxLayout(group);
    layout->setSpacing(8);
    layout->setContentsMargins(10, 12, 10, 10);

    QHBoxLayout *countLayout = new QHBoxLayout();
    countLayout->setSpacing(6);
    auto addCount = [this, &countLayout, group](const QString &labelText, QSpinBox *&spin,
                                                int minimum, int maximum)
    {
        countLayout->addWidget(new QLabel(labelText, group));
        spin = new QSpinBox(group);
        spin->setRange(minimum, maximum);
        spin->setFixedWidth(64);
        countLayout->addWidget(spin);
        connect(spin, QOverload<int>::of(&QSpinBox::valueChanged),
                this, &RateScheduleConfigDialog::onParameterCountChanged);
    };
    addCount(QStringLiteral("年时区数 p:"), m_yearZoneCountSpin, 1, 14);
    addCount(QStringLiteral("日时段表数 q:"), m_dayScheduleTableCountSpin, 1, 8);
    addCount(QStringLiteral("日时段数 m:"), m_dayScheduleCountSpin, 1, 14);
    addCount(QStringLiteral("费率数 k:"), m_rateCountSpin, 1, 8);
    countLayout->addStretch();
    layout->addLayout(countLayout);

    m_updatingEditors = true;
    m_yearZoneCountSpin->setValue(m_config.yearZoneCount);
    m_dayScheduleTableCountSpin->setValue(m_config.dayScheduleTableCount);
    m_dayScheduleCountSpin->setValue(m_config.dayScheduleCount);
    m_rateCountSpin->setValue(m_config.rateCount);
    m_updatingEditors = false;

    QSplitter *splitter = new QSplitter(Qt::Vertical, group);
    splitter->setChildrenCollapsible(false);

    QWidget *yearZonePanel = new QWidget(splitter);
    QVBoxLayout *yearZoneLayout = new QVBoxLayout(yearZonePanel);
    yearZoneLayout->setContentsMargins(0, 0, 0, 0);
    yearZoneLayout->setSpacing(4);
    yearZoneLayout->addWidget(new QLabel(QStringLiteral("时区表（月 / 日 / 日时段表号）"), yearZonePanel));
    m_yearZoneTable = new QTableWidget(yearZonePanel);
    m_yearZoneTable->setColumnCount(3);
    m_yearZoneTable->setHorizontalHeaderLabels({QStringLiteral("月"), QStringLiteral("日"), QStringLiteral("日时段表号")});
    m_yearZoneTable->verticalHeader()->setVisible(false);
    m_yearZoneTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_yearZoneTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_yearZoneTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_yearZoneTable->setMinimumHeight(160);
    yearZoneLayout->addWidget(m_yearZoneTable);
    splitter->addWidget(yearZonePanel);

    QWidget *daySchedulePanel = new QWidget(splitter);
    QVBoxLayout *dayScheduleLayout = new QVBoxLayout(daySchedulePanel);
    dayScheduleLayout->setContentsMargins(0, 0, 0, 0);
    dayScheduleLayout->setSpacing(4);
    dayScheduleLayout->addWidget(new QLabel(QStringLiteral("日时段表（开始时间 / 费率号）"), daySchedulePanel));
    m_dayScheduleTabWidget = new QTabWidget(daySchedulePanel);
    m_dayScheduleTabWidget->setMinimumHeight(200);
    dayScheduleLayout->addWidget(m_dayScheduleTabWidget);
    splitter->addWidget(daySchedulePanel);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);

    layout->addWidget(splitter, 1);
    return group;
}

QWidget *RateScheduleConfigDialog::setupResultGroup()
{
    QGroupBox *group = new QGroupBox(QStringLiteral("生成帧"), this);
    QVBoxLayout *layout = new QVBoxLayout(group);
    layout->setSpacing(8);
    layout->setContentsMargins(10, 12, 10, 10);

    m_statusLabel = new QLabel(group);
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    m_frameTable = new QTableWidget(group);
    m_frameTable->setColumnCount(3);
    m_frameTable->setHorizontalHeaderLabels({QStringLiteral("DI"), QStringLiteral("说明"), QStringLiteral("帧(HEX)")});
    m_frameTable->verticalHeader()->setVisible(false);
    m_frameTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_frameTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_frameTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_frameTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_frameTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_frameTable->horizontalHeader()->setStretchLastSection(true);
    m_frameTable->setWordWrap(false);
    connect(m_frameTable, &QTableWidget::cellDoubleClicked, this,
            [this](int, int)
            {
                onParseSelectedClicked();
            });

    QSplitter *resultSplitter = new QSplitter(Qt::Vertical, group);
    resultSplitter->setChildrenCollapsible(false);
    resultSplitter->addWidget(m_frameTable);

    QWidget *jsonPanel = new QWidget(resultSplitter);
    QVBoxLayout *jsonLayout = new QVBoxLayout(jsonPanel);
    jsonLayout->setContentsMargins(0, 0, 0, 0);
    jsonLayout->setSpacing(4);
    QHBoxLayout *jsonHeaderLayout = new QHBoxLayout();
    jsonHeaderLayout->addWidget(new QLabel(QStringLiteral("JSON 协议"), jsonPanel));
    jsonHeaderLayout->addStretch();
    m_copyJsonButton = new QPushButton(QStringLiteral("复制JSON"), jsonPanel);
    connect(m_copyJsonButton, &QPushButton::clicked, this, &RateScheduleConfigDialog::onCopyJsonClicked);
    jsonHeaderLayout->addWidget(m_copyJsonButton);
    jsonLayout->addLayout(jsonHeaderLayout);

    m_jsonEdit = new QPlainTextEdit(jsonPanel);
    m_jsonEdit->setReadOnly(true);
    m_jsonEdit->setUndoRedoEnabled(false);
    m_jsonEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_jsonEdit->setPlaceholderText(QStringLiteral("配置合法后将在此生成 JSON 协议"));
    m_jsonEdit->setMinimumHeight(150);
    jsonLayout->addWidget(m_jsonEdit, 1);
    resultSplitter->addWidget(jsonPanel);
    resultSplitter->setStretchFactor(0, 1);
    resultSplitter->setStretchFactor(1, 1);
    resultSplitter->setSizes(QList<int>() << 300 << 220);
    layout->addWidget(resultSplitter, 1);

    QHBoxLayout *actionLayout = new QHBoxLayout();
    actionLayout->setSpacing(6);
    actionLayout->addWidget(new QLabel(QStringLiteral("复制格式:"), group));
    m_displayFormatCombo = new QComboBox(group);
    m_displayFormatCombo->addItems({QStringLiteral("紧凑HEX"), QStringLiteral("空格分隔HEX")});
    connect(m_displayFormatCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &RateScheduleConfigDialog::onDisplayFormatChanged);
    actionLayout->addWidget(m_displayFormatCombo);
    actionLayout->addStretch();

    m_copySelectedButton = new QPushButton(QStringLiteral("复制选中"), group);
    connect(m_copySelectedButton, &QPushButton::clicked, this, &RateScheduleConfigDialog::onCopySelectedClicked);
    actionLayout->addWidget(m_copySelectedButton);

    m_copyAllButton = new QPushButton(QStringLiteral("复制全部"), group);
    connect(m_copyAllButton, &QPushButton::clicked, this, &RateScheduleConfigDialog::onCopyAllClicked);
    actionLayout->addWidget(m_copyAllButton);

    m_parseSelectedButton = new QPushButton(QStringLiteral("解析选中"), group);
    connect(m_parseSelectedButton, &QPushButton::clicked, this, &RateScheduleConfigDialog::onParseSelectedClicked);
    actionLayout->addWidget(m_parseSelectedButton);

    layout->addLayout(actionLayout);
    return group;
}

void RateScheduleConfigDialog::rebuildYearZoneTable()
{
    m_yearZoneTable->clearContents();
    m_yearZoneTable->setRowCount(m_config.yearZones.size());
    const int maxScheduleTable = qMax(1, m_config.dayScheduleTableCount);

    for (int row = 0; row < m_config.yearZones.size(); ++row)
    {
        const RateScheduleYearZoneEntry entry = m_config.yearZones.at(row);

        QSpinBox *monthSpin = new QSpinBox(m_yearZoneTable);
        monthSpin->setRange(1, 12);
        monthSpin->setValue(entry.month);
        connect(monthSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, row](int value)
                {
                    if (m_updatingEditors || row >= m_config.yearZones.size())
                    {
                        return;
                    }
                    m_config.yearZones[row].month = value;
                    refreshFrames();
                });
        m_yearZoneTable->setCellWidget(row, 0, monthSpin);

        QSpinBox *daySpin = new QSpinBox(m_yearZoneTable);
        daySpin->setRange(1, 31);
        daySpin->setValue(entry.day);
        connect(daySpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, row](int value)
                {
                    if (m_updatingEditors || row >= m_config.yearZones.size())
                    {
                        return;
                    }
                    m_config.yearZones[row].day = value;
                    refreshFrames();
                });
        m_yearZoneTable->setCellWidget(row, 1, daySpin);

        QSpinBox *tableSpin = new QSpinBox(m_yearZoneTable);
        tableSpin->setRange(1, maxScheduleTable);
        tableSpin->setValue(qBound(1, entry.scheduleTable, maxScheduleTable));
        connect(tableSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, row](int value)
                {
                    if (m_updatingEditors || row >= m_config.yearZones.size())
                    {
                        return;
                    }
                    m_config.yearZones[row].scheduleTable = value;
                    refreshFrames();
                });
        m_yearZoneTable->setCellWidget(row, 2, tableSpin);
    }
}

void RateScheduleConfigDialog::rebuildDayScheduleTabs()
{
    const int previousTabIndex = m_dayScheduleTabWidget->currentIndex();
    m_dayScheduleTabWidget->clear();
    const int maxRate = qMax(1, m_config.rateCount);

    for (int tableIndex = 0; tableIndex < m_config.daySchedules.size(); ++tableIndex)
    {
        QTableWidget *table = new QTableWidget(m_dayScheduleTabWidget);
        table->setColumnCount(2);
        table->setHorizontalHeaderLabels({QStringLiteral("开始时间"), QStringLiteral("费率号")});
        table->verticalHeader()->setVisible(false);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionMode(QAbstractItemView::NoSelection);
        table->setRowCount(m_config.daySchedules.at(tableIndex).size());

        for (int row = 0; row < m_config.daySchedules.at(tableIndex).size(); ++row)
        {
            const RateScheduleDaySlot slot = m_config.daySchedules.at(tableIndex).at(row);

            QTimeEdit *timeEdit = new QTimeEdit(table);
            timeEdit->setDisplayFormat(QStringLiteral("HH:mm"));
            timeEdit->setTime(QTime(slot.hour, slot.minute));
            connect(timeEdit, &QTimeEdit::timeChanged, this, [this, tableIndex, row](const QTime &time)
                    {
                        if (m_updatingEditors ||
                            tableIndex >= m_config.daySchedules.size() ||
                            row >= m_config.daySchedules.at(tableIndex).size())
                        {
                            return;
                        }
                        m_config.daySchedules[tableIndex][row].hour = time.hour();
                        m_config.daySchedules[tableIndex][row].minute = time.minute();
                        refreshFrames();
                    });
            table->setCellWidget(row, 0, timeEdit);

            QSpinBox *rateSpin = new QSpinBox(table);
            rateSpin->setRange(1, maxRate);
            rateSpin->setValue(qBound(1, slot.rate, maxRate));
            connect(rateSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, tableIndex, row](int value)
                    {
                        if (m_updatingEditors ||
                            tableIndex >= m_config.daySchedules.size() ||
                            row >= m_config.daySchedules.at(tableIndex).size())
                        {
                            return;
                        }
                        m_config.daySchedules[tableIndex][row].rate = value;
                        refreshFrames();
                    });
            table->setCellWidget(row, 1, rateSpin);
        }

        m_dayScheduleTabWidget->addTab(table, QStringLiteral("表%1").arg(tableIndex + 1));
    }

    if (m_config.daySchedules.isEmpty())
    {
        return;
    }
    m_dayScheduleTabWidget->setCurrentIndex(qBound(0, previousTabIndex,
                                                   m_config.daySchedules.size() - 1));
}

void RateScheduleConfigDialog::resizeConfigToCounts()
{
    // 时区表行数
    while (m_config.yearZones.size() < m_config.yearZoneCount)
    {
        RateScheduleYearZoneEntry entry;
        if (!m_config.yearZones.isEmpty())
        {
            const RateScheduleYearZoneEntry &last = m_config.yearZones.last();
            entry.month = qMin(12, last.month + 1);
            entry.day = 1;
            entry.scheduleTable = qBound(1, last.scheduleTable, m_config.dayScheduleTableCount);
        }
        m_config.yearZones.append(entry);
    }
    while (m_config.yearZones.size() > m_config.yearZoneCount)
    {
        m_config.yearZones.removeLast();
    }
    for (RateScheduleYearZoneEntry &entry : m_config.yearZones)
    {
        entry.scheduleTable = qBound(1, entry.scheduleTable, m_config.dayScheduleTableCount);
    }

    // 日时段表张数
    while (m_config.daySchedules.size() < m_config.dayScheduleTableCount)
    {
        m_config.daySchedules.append(defaultDaySlots(m_config.dayScheduleCount));
    }
    while (m_config.daySchedules.size() > m_config.dayScheduleTableCount)
    {
        m_config.daySchedules.removeLast();
    }

    // 每张日时段表项数
    for (QList<RateScheduleDaySlot> &tableSlots : m_config.daySchedules)
    {
        while (tableSlots.size() < m_config.dayScheduleCount)
        {
            RateScheduleDaySlot slot;
            if (!tableSlots.isEmpty())
            {
                slot = tableSlots.last();
            }
            tableSlots.append(slot);
        }
        while (tableSlots.size() > m_config.dayScheduleCount)
        {
            tableSlots.removeLast();
        }
        for (RateScheduleDaySlot &slot : tableSlots)
        {
            slot.rate = qBound(1, slot.rate, m_config.rateCount);
        }
    }
}

void RateScheduleConfigDialog::onParameterCountChanged()
{
    if (m_updatingEditors)
    {
        return;
    }

    m_config.yearZoneCount = m_yearZoneCountSpin->value();
    m_config.dayScheduleTableCount = m_dayScheduleTableCountSpin->value();
    m_config.dayScheduleCount = m_dayScheduleCountSpin->value();
    m_config.rateCount = m_rateCountSpin->value();

    resizeConfigToCounts();

    m_updatingEditors = true;
    rebuildYearZoneTable();
    rebuildDayScheduleTabs();
    m_updatingEditors = false;
    refreshFrames();
}

void RateScheduleConfigDialog::onEditorChanged()
{
    if (m_updatingEditors)
    {
        return;
    }
    refreshFrames();
}

void RateScheduleConfigDialog::onDisplayFormatChanged(int index)
{
    Q_UNUSED(index);
    // 复制时按当前格式处理，无需重建帧列表
}

RateScheduleFrameRequest RateScheduleConfigDialog::currentRequest() const
{
    RateScheduleFrameRequest request;
    request.meterAddress = m_addressEdit->text().trimmed();
    request.permissionCode = m_permissionEdit->text().trimmed();
    request.password = m_passwordEdit->text().trimmed();
    request.operatorCode = m_operatorCodeEdit->text().trimmed();
    request.setIndex = m_setComboBox->currentIndex();
    request.includePrefixFE = m_includePrefixFECheckBox->isChecked();
    return request;
}

QString RateScheduleConfigDialog::compactFrameHex(const QByteArray &rawFrame) const
{
    return QString::fromLatin1(rawFrame.toHex()).toUpper();
}

QString RateScheduleConfigDialog::formatFrameHex(const QByteArray &rawFrame) const
{
    if (m_displayFormatCombo && m_displayFormatCombo->currentIndex() == 1)
    {
        return QString::fromLatin1(rawFrame.toHex(' ')).toUpper();
    }
    return compactFrameHex(rawFrame);
}

void RateScheduleConfigDialog::refreshFrames()
{
    const ui::ThemePalette palette = m_isDarkTheme ? ui::darkPalette() : ui::lightPalette();
    QList<GeneratedRateScheduleFrame> frames;
    QString errorMessage;
    if (!buildRateScheduleFrames(m_config, currentRequest(), &frames, &errorMessage))
    {
        m_frames.clear();
        m_frameTable->setRowCount(0);
        m_jsonEdit->clear();
        m_statusLabel->setText(errorMessage);
        m_statusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(palette.danger));
        m_copySelectedButton->setEnabled(false);
        m_copyAllButton->setEnabled(false);
        m_copyJsonButton->setEnabled(false);
        m_parseSelectedButton->setEnabled(false);
        return;
    }

    m_frames = frames;
    m_frameTable->setRowCount(frames.size());
    for (int row = 0; row < frames.size(); ++row)
    {
        const GeneratedRateScheduleFrame &frame = frames.at(row);
        m_frameTable->setItem(row, 0, new QTableWidgetItem(frame.diCode));
        m_frameTable->setItem(row, 1, new QTableWidgetItem(frame.description));
        const QString frameHex = compactFrameHex(frame.rawFrame);
        QTableWidgetItem *frameItem = new QTableWidgetItem(frameHex);
        frameItem->setToolTip(frameHex);
        m_frameTable->setItem(row, 2, frameItem);
    }

    m_jsonEdit->setPlainText(buildRateScheduleJson(m_config,
                                                  m_addressEdit->text().trimmed(),
                                                  m_setComboBox->currentIndex()));
    m_copyJsonButton->setEnabled(true);

    m_statusLabel->setText(QStringLiteral("共生成 %1 帧（%2）")
                               .arg(frames.size())
                               .arg(m_setComboBox->currentText()));
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(palette.success));
    m_copySelectedButton->setEnabled(true);
    m_copyAllButton->setEnabled(true);
    m_parseSelectedButton->setEnabled(true);

    if (m_frameTable->currentRow() < 0 || m_frameTable->currentRow() >= frames.size())
    {
        m_frameTable->setCurrentCell(0, 0);
    }
}

int RateScheduleConfigDialog::selectedFrameRow() const
{
    if (!m_frameTable)
    {
        return -1;
    }
    const int row = m_frameTable->currentRow();
    if (row < 0 || row >= m_frames.size())
    {
        return -1;
    }
    return row;
}

void RateScheduleConfigDialog::onCopySelectedClicked()
{
    const int row = selectedFrameRow();
    if (row < 0)
    {
        return;
    }
    QApplication::clipboard()->setText(formatFrameHex(m_frames.at(row).rawFrame));
}

void RateScheduleConfigDialog::onCopyAllClicked()
{
    if (m_frames.isEmpty())
    {
        return;
    }

    QStringList lines;
    lines.reserve(m_frames.size());
    for (const GeneratedRateScheduleFrame &frame : m_frames)
    {
        lines.append(formatFrameHex(frame.rawFrame));
    }
    QApplication::clipboard()->setText(lines.join(QChar('\n')));
}

void RateScheduleConfigDialog::onCopyJsonClicked()
{
    if (m_jsonEdit)
    {
        QApplication::clipboard()->setText(m_jsonEdit->toPlainText());
    }
}

void RateScheduleConfigDialog::onParseSelectedClicked()
{
    const int row = selectedFrameRow();
    if (row < 0)
    {
        return;
    }
    showFrameParseDialog(compactFrameHex(m_frames.at(row).rawFrame));
}

void RateScheduleConfigDialog::showFrameParseDialog(const QString &frameHex)
{
    if (!m_frameParseDialog)
    {
        m_frameParseDialog = new FrameParseDialog(this);
        m_frameParseDialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_frameParseDialog, &QObject::destroyed, this, [this]()
                { m_frameParseDialog = nullptr; });
        if (m_isDarkTheme)
        {
            m_frameParseDialog->applyDarkTheme();
        }
        else
        {
            m_frameParseDialog->applyLightTheme();
        }
    }
    m_frameParseDialog->setFrameHex(frameHex);
    m_frameParseDialog->show();
    m_frameParseDialog->raise();
    m_frameParseDialog->activateWindow();
}

void RateScheduleConfigDialog::setDefaultMeterAddress(const QString &address)
{
    if (address.isEmpty() || !m_addressEdit)
    {
        return;
    }

    const QString currentText = m_addressEdit->text().trimmed();
    if (currentText.isEmpty() || currentText == m_lastDefaultAddress)
    {
        m_addressEdit->setText(address);
    }
    m_lastDefaultAddress = address;
}

void RateScheduleConfigDialog::setDefaultMeterCredentials(const QString &password,
                                                          const QString &operatorCode)
{
    if (m_passwordEdit && !password.isEmpty())
    {
        const QString currentPassword = m_passwordEdit->text().trimmed();
        if (currentPassword.isEmpty() || currentPassword == m_lastDefaultPassword)
        {
            m_passwordEdit->setText(password);
        }
        m_lastDefaultPassword = password;
    }

    if (m_operatorCodeEdit && !operatorCode.isEmpty())
    {
        const QString currentOperatorCode = m_operatorCodeEdit->text().trimmed();
        if (currentOperatorCode.isEmpty() || currentOperatorCode == m_lastDefaultOperatorCode)
        {
            m_operatorCodeEdit->setText(operatorCode);
        }
        m_lastDefaultOperatorCode = operatorCode;
    }
}

void RateScheduleConfigDialog::setIncludePrefixFE(bool includePrefixFE)
{
    if (!m_includePrefixFECheckBox)
    {
        return;
    }

    if (m_includePrefixFECheckBox->isChecked() == m_lastDefaultIncludePrefixFE)
    {
        m_includePrefixFECheckBox->setChecked(includePrefixFE);
    }
    m_lastDefaultIncludePrefixFE = includePrefixFE;
}

void RateScheduleConfigDialog::applyTheme()
{
    const ui::ThemePalette palette = m_isDarkTheme ? ui::darkPalette() : ui::lightPalette();
    setStyleSheet(ui::applyThemeTokens(rateScheduleStyleTemplate(), palette));
    if (m_jsonEdit)
    {
        // QPlainTextEdit 在部分样式继承路径下不会应用父级 QSS 底色，同时直接设置样式表和调色板
        m_jsonEdit->setStyleSheet(QStringLiteral(
                                      "QPlainTextEdit { background-color: %1; color: %2; border: 1px solid %3;"
                                      " border-radius: 4px; padding: 4px; selection-background-color: %4;"
                                      " selection-color: %5; }")
                                      .arg(palette.panelBg, palette.text, palette.border, palette.accent, palette.onAccent));
        QPalette jsonPalette = m_jsonEdit->palette();
        jsonPalette.setColor(QPalette::Base, QColor(palette.panelBg));
        jsonPalette.setColor(QPalette::Text, QColor(palette.text));
        m_jsonEdit->setPalette(jsonPalette);
    }
    refreshFrames();
}

void RateScheduleConfigDialog::applyDarkTheme()
{
    m_isDarkTheme = true;
    applyTheme();
    if (m_frameParseDialog)
    {
        m_frameParseDialog->applyDarkTheme();
    }
}

void RateScheduleConfigDialog::applyLightTheme()
{
    m_isDarkTheme = false;
    applyTheme();
    if (m_frameParseDialog)
    {
        m_frameParseDialog->applyLightTheme();
    }
}

void RateScheduleConfigDialog::closeEvent(QCloseEvent *event)
{
    emit dialogClosed();
    QDialog::closeEvent(event);
}
