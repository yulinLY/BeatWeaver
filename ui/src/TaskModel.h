// ============================================================================
//  TaskModel.h  -  任务与模板的数据记录（只记不执行）
//  ---------------------------------------------------------------------------
//  需求原文："模板也是如此，但不执行，只记"
//
//  也就是说：
//    · 新建任务只把用户勾选的选项与参数**记录下来**（保存成 JSON）
//    · 编辑模板同理，只保存模板定义
//    · 本界面**不调用 bw.exe**、不生成谱面、不写任何谱面文件
//
//  数据保存位置：%APPDATA%/BeatWeaverStudio/
//      tasks.json      任务列表
//      templates.json  模板列表
// ============================================================================
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace bw {

// ---------------------------------------------------------------------------
//  一个任务 = 用户勾选的一组选项 + 参数
// ---------------------------------------------------------------------------
struct TaskRecord {
    QString     id;             // 唯一 id（时间戳）
    QString     name;           // 任务名（可由用户填）
    QString     audioPath;      // 音频文件
    QString     templateName;   // 使用的模板名（可为空 = 不用模板）
    QJsonObject options;        // 勾选项与参数（key 为稳定的英文标识）
    QString     createdAt;      // 创建时间
    bool        enabled = true; // 任务是否启用

    QJsonObject toJson() const;
    static TaskRecord fromJson(const QJsonObject& o);
};

// ---------------------------------------------------------------------------
//  一个模板 = 一组预设的选项值（只记录，不执行）
// ---------------------------------------------------------------------------
struct TemplateRecord {
    QString     name;        // 模板名
    QString     description; // 说明（大白话）
    QJsonObject options;     // 预设值
    QString     createdAt;

    QJsonObject toJson() const;
    static TemplateRecord fromJson(const QJsonObject& o);
};

// ---------------------------------------------------------------------------
//  存储：读写 JSON 文件
// ---------------------------------------------------------------------------
class TaskStore {
public:
    TaskStore();

    // 数据目录（%APPDATA%/BeatWeaverStudio）
    QString dataDir() const;
    QString tasksFile() const;
    QString templatesFile() const;

    // ---- 任务 ----
    QList<TaskRecord> tasks() const { return tasks_; }
    void              addTask(const TaskRecord& t);
    void              removeTask(const QString& id);
    void              updateTask(const TaskRecord& t);

    // ---- 模板 ----
    QList<TemplateRecord> templates() const { return templates_; }
    void                  addTemplate(const TemplateRecord& t);
    void                  removeTemplate(const QString& name);
    // 按名字查找（找不到返回空 TemplateRecord，name 为空）
    TemplateRecord        findTemplate(const QString& name) const;

    void load();
    void saveTasks();
    void saveTemplates();

    QString lastError() const { return lastError_; }

private:
    QList<TaskRecord>     tasks_;
    QList<TemplateRecord> templates_;
    QString               lastError_;
};

// ---------------------------------------------------------------------------
//  选项定义：把"大白话"文案与内部 key 绑在一起
// ---------------------------------------------------------------------------
//  UI 里展示的是中文大白话，存盘用稳定的英文 key，
//  这样以后改文案不会破坏已保存的数据。
struct OptionDef {
    QString key;          // 存盘用（英文）
    QString label;        // 大白话标题
    QString hint;         // 一句话解释
    QList<struct SubOption> subs;  // 勾选后展开的参数
};

struct SubOption {
    QString key;      // 存盘用
    QString label;    // 大白话
    enum Kind { Combo, Spin, Text } kind = Combo;
    QStringList choices;   // Combo 的选项
    QString     defaultValue;
    QString     hint;
};

// 内置的选项定义（新建任务与模板编辑共用同一份定义，保证一致）
const QList<OptionDef>& optionDefinitions();

}  // namespace bw
