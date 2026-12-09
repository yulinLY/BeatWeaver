// ============================================================================
//  NewTaskDialog.h  -  新建任务弹窗
//  ---------------------------------------------------------------------------
//  交互（按需求）：
//    1. 勾选要做的事（大白话）
//    2. 勾上之后，下方**展开**对应的参数（也是大白话）
//    3. 可以点"导入模板"直接把模板里的勾选一次性套进来
//    4. 只记录，不执行
// ============================================================================
#pragma once

#include "GlassDialog.h"
#include <QHash>
#include <QJsonObject>

#include "TaskModel.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QVBoxLayout;
class QWidget;

namespace bw {

class NewTaskDialog : public GlassDialog {
    Q_OBJECT

public:
    explicit NewTaskDialog(const QList<TemplateRecord>& templates, QWidget* parent = nullptr);

    // 用户点"保存任务"后，用这两个取结果
    TaskRecord       result() const;
    // 是否勾选了"顺便存成模板"
    bool             wantsTemplate() const;
    QString          newTemplateName() const;
    QString          newTemplateDesc() const;

private slots:
    void onImportTemplate();

private:
    // 构建一个选项组：勾选框 + 可展开的参数区
    void buildOptionGroup(const OptionDef& def);

    // 勾选状态变化时展开/收起参数区
    void updateParamVisibility();

    // 把模板里的值套进界面
    void applyTemplate(const TemplateRecord& t);

    // 从界面读取当前所有值
    QJsonObject collectOptions() const;

    QList<TemplateRecord> templates_;

    // ---- 顶部 ----
    QLineEdit* audioEdit_    = nullptr;
    QLineEdit* nameEdit_     = nullptr;
    QComboBox* templateBox_  = nullptr;
    QLabel*    templateHint_ = nullptr;
    QLabel*    summaryLabel_ = nullptr;

    // ---- 选项区 ----
    QWidget*   optionContainer_ = nullptr;
    QVBoxLayout* optionLayout_  = nullptr;

    // 每个选项组：勾选框 -> 参数容器
    struct GroupWidgets {
        QCheckBox*  check  = nullptr;
        QWidget*    params = nullptr;
        QJsonObject values;   // 参数控件按 key 索引
    };
    QList<GroupWidgets>         groups_;
    QHash<QString, QCheckBox*>  checkByKey_;

    // 参数控件（用于读值）：key -> 控件指针
    QHash<QString, QWidget*>    paramWidgets_;

    // ---- 底部 ----
    QCheckBox* saveAsTemplate_  = nullptr;
    QLineEdit* newTplName_      = nullptr;
    QLineEdit* newTplDesc_      = nullptr;
};

}  // namespace bw




