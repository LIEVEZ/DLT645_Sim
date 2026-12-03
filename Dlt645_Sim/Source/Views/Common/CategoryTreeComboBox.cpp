#include "CategoryTreeComboBox.h"

#include <QColor>
#include <QMenu>
#include <QPalette>
#include <QPoint>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QWidgetAction>

#include <functional>

CategoryTreeComboBox::CategoryTreeComboBox(QWidget *parent)
    : QComboBox(parent),
      m_menu(new QMenu(this)),
      m_tree(new QTreeWidget(m_menu))
{
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setMinimumWidth(300);
    m_tree->setMaximumHeight(420);
    m_tree->setFocusPolicy(Qt::StrongFocus);

    QWidgetAction *action = new QWidgetAction(m_menu);
    action->setDefaultWidget(m_tree);
    m_menu->addAction(action);

    connect(m_tree, &QTreeWidget::itemClicked,
            this, &CategoryTreeComboBox::onTreeItemClicked);
    connect(m_tree, &QTreeWidget::itemActivated,
            this, &CategoryTreeComboBox::onTreeItemClicked);
    connect(this, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this]()
            { syncTreeSelection(); });

    applyTheme(ui::darkPalette());
}

void CategoryTreeComboBox::setTreeItems(const QList<CategoryTreeItem> &items)
{
    const QString previous = currentText();
    m_treeItems = items;

    {
        const QSignalBlocker blocker(this);
        clear();

        std::function<void(const CategoryTreeItem &)> addLeafKeys =
            [&](const CategoryTreeItem &node)
        {
            if (!node.key.isEmpty())
            {
                addItem(node.key);
            }

            for (const CategoryTreeItem &child : node.children)
            {
                addLeafKeys(child);
            }
        };

        for (const CategoryTreeItem &item : m_treeItems)
        {
            addLeafKeys(item);
        }

        const int previousIndex = findText(previous);
        if (previousIndex >= 0)
        {
            setCurrentIndex(previousIndex);
        }
        else if (count() > 0)
        {
            setCurrentIndex(0);
        }
    }

    rebuildTree();
    syncTreeSelection();
}

void CategoryTreeComboBox::applyTheme(const ui::ThemePalette &palette)
{
    if (!m_menu || !m_tree)
    {
        return;
    }

    QString sheet = QStringLiteral(
        "QMenu { background-color: %1; color: %3; border: 1px solid %2; padding: 4px; }"
        "QTreeWidget { background-color: %1; color: %3; border: none; outline: 0; }"
        "QTreeWidget::item { padding: 3px 4px; }"
        "QTreeWidget::item:hover { background-color: %6; }"
        "QTreeWidget::item:selected { background-color: %4; color: %5; }");
    sheet = sheet.arg(palette.windowBg)
                .arg(palette.border)
                .arg(palette.text)
                .arg(palette.accent)
                .arg(palette.onAccent)
                .arg(palette.panelHover);

    m_menu->setStyleSheet(sheet);
    m_tree->setStyleSheet(sheet);

    QPalette treePalette = m_tree->palette();
    treePalette.setColor(QPalette::Base, QColor(palette.panelBg));
    treePalette.setColor(QPalette::Window, QColor(palette.panelBg));
    treePalette.setColor(QPalette::Text, QColor(palette.text));
    treePalette.setColor(QPalette::WindowText, QColor(palette.text));
    treePalette.setColor(QPalette::ButtonText, QColor(palette.text));
    m_tree->setPalette(treePalette);
}

void CategoryTreeComboBox::showPopup()
{
    if (count() <= 0 || !m_menu)
    {
        QComboBox::showPopup();
        return;
    }

    syncTreeSelection();
    m_menu->setMinimumWidth(qMax(width(), 300));
    m_menu->popup(mapToGlobal(QPoint(0, height())));
}

void CategoryTreeComboBox::hidePopup()
{
    if (m_menu)
    {
        m_menu->hide();
    }

    QComboBox::hidePopup();
}

void CategoryTreeComboBox::rebuildTree()
{
    if (!m_tree)
    {
        return;
    }

    m_tree->clear();
    for (const CategoryTreeItem &item : m_treeItems)
    {
        appendTreeItem(nullptr, item);
    }
}

void CategoryTreeComboBox::appendTreeItem(QTreeWidgetItem *parentItem, const CategoryTreeItem &node)
{
    QTreeWidgetItem *item = parentItem
                                ? new QTreeWidgetItem(parentItem)
                                : new QTreeWidgetItem(m_tree);
    item->setText(0, node.label);
    item->setData(0, Qt::UserRole, node.key);
    if (node.key.isEmpty())
    {
        item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
    }

    for (const CategoryTreeItem &child : node.children)
    {
        appendTreeItem(item, child);
    }
}

void CategoryTreeComboBox::syncTreeSelection()
{
    if (!m_tree)
    {
        return;
    }

    const QString currentKey = currentText();
    if (currentKey.isEmpty())
    {
        m_tree->clearSelection();
        return;
    }

    std::function<QTreeWidgetItem *(QTreeWidgetItem *)> findItem =
        [&](QTreeWidgetItem *parentItem) -> QTreeWidgetItem *
    {
        const int childCount = parentItem ? parentItem->childCount() : m_tree->topLevelItemCount();
        for (int index = 0; index < childCount; ++index)
        {
            QTreeWidgetItem *item = parentItem ? parentItem->child(index) : m_tree->topLevelItem(index);
            if (item->data(0, Qt::UserRole).toString() == currentKey)
            {
                return item;
            }

            if (QTreeWidgetItem *found = findItem(item))
            {
                return found;
            }
        }

        return nullptr;
    };

    QTreeWidgetItem *item = findItem(nullptr);
    if (!item)
    {
        m_tree->clearSelection();
        return;
    }

    for (QTreeWidgetItem *parentItem = item->parent(); parentItem; parentItem = parentItem->parent())
    {
        parentItem->setExpanded(true);
    }

    m_tree->setCurrentItem(item);
    m_tree->scrollToItem(item);
}

void CategoryTreeComboBox::onTreeItemClicked(QTreeWidgetItem *item, int column)
{
    Q_UNUSED(column);

    if (!item)
    {
        return;
    }

    const QString key = item->data(0, Qt::UserRole).toString();
    if (key.isEmpty())
    {
        item->setExpanded(!item->isExpanded());
        return;
    }

    const int index = findText(key);
    if (index >= 0)
    {
        setCurrentIndex(index);
    }

    hidePopup();
}
