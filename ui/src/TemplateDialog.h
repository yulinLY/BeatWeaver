// ============================================================================
//  TemplateDialog.h  -  模板管理弹窗（只记不执行）
//  ---------------------------------------------------------------------------
//  与新建任务共用同一份选项定义，保证"模板里存的东西"和"任务里能勾的东西"
//  完全一致。编辑模板同样只保存，不生成谱面。
// ============================================================================
#pragma once

#include "GlassDialog.h"
#include <QHash>

#include "TaskModel.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QVBoxLayout;
class QWidget;

namespace bw {

class TemplateDialog : public GlassDialog {
    Q_OBJECT

public:
    explicit TemplateDialog(TaskStore* store, QWidget* parent = nullptr);

    // 模板列表是否被修改过（供主窗口刷新）
    bool changed() const { return changed_; }

private slots:
    void onSelectTemplate();
    void onNewTemplate();
    void onSaveTemplate();
    void onDeleteTemplate();

private:
    void buildOptionGroups(QWidget* container, QVBoxLayout* layout);
    void loadTemplateIntoForm(const TemplateRecord& t);
    QJsonObject collectOptions() const;
    void updateParamVisibility();
    void refreshList();

    TaskStore* store_ = nullptr;
    bool       changed_ = false;

    QListWidget* list_        = nullptr;
    QLineEdit*   nameEdit_    = nullptr;
    QLineEdit*   descEdit_    = nullptr;
    QWidget*     formHost_    = nullptr;

    struct GroupWidgets {
        QCheckBox* check  = nullptr;
        QWidget*   params = nullptr;
        QString    key;
    };
    QList<GroupWidgets>        groups_;
    QHash<QString, QCheckBox*> checkByKey_;
    QHash<QString, QWidget*>   paramWidgets_;

    QString currentName_;   // 当前正在编辑的模板名（空 = 新建）
};

}  // namespace bw




