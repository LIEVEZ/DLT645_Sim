#ifndef CATEGORYTREECOMBOBOX_H
#define CATEGORYTREECOMBOBOX_H

#include <QComboBox>
#include <QList>
#include <QString>

#include "Utils/UiTheme.h"

class QMenu;
class QTreeWidget;
class QTreeWidgetItem;

/**
 * @brief 树形分类下拉项
 *
 * label 为树节点显示文字；key 为空表示只用于展开分组的非叶子节点，
 * 非空时对应下拉框中的数据分类键。
 */
struct CategoryTreeItem
{
    QString label;
    QString key;
    QList<CategoryTreeItem> children;
};

/**
 * @brief 支持树形弹出菜单的下拉框
 *
 * 下拉列表使用 QTreeWidget 展示分组层级，叶子节点被选中后同步到
 * QComboBox 的普通条目索引，因此调用方仍可按 currentText()/findText()
 * 使用扁平分类键。
 */
class CategoryTreeComboBox : public QComboBox
{
    Q_OBJECT

public:
    explicit CategoryTreeComboBox(QWidget *parent = nullptr);

    void setTreeItems(const QList<CategoryTreeItem> &items);
    void applyTheme(const ui::ThemePalette &palette);

    void showPopup() override;
    void hidePopup() override;

private:
    void rebuildTree();
    void appendTreeItem(QTreeWidgetItem *parentItem, const CategoryTreeItem &node);
    void syncTreeSelection();
    void onTreeItemClicked(QTreeWidgetItem *item, int column);

    QList<CategoryTreeItem> m_treeItems;
    QMenu *m_menu;
    QTreeWidget *m_tree;
};

#endif // CATEGORYTREECOMBOBOX_H
