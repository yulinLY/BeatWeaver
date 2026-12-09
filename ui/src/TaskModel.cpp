// ============================================================================
//  TaskModel.cpp  -  任务/模板存储与选项定义
// ============================================================================
#include "TaskModel.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

namespace bw {

// ---------------------------------------------------------------------------
//  TaskRecord
// ---------------------------------------------------------------------------
QJsonObject TaskRecord::toJson() const {
    QJsonObject o;
    o["id"]           = id;
    o["name"]         = name;
    o["audioPath"]    = audioPath;
    o["templateName"] = templateName;
    o["options"]      = options;
    o["createdAt"]    = createdAt;
    o["enabled"]      = enabled;
    return o;
}

TaskRecord TaskRecord::fromJson(const QJsonObject& o) {
    TaskRecord t;
    t.id           = o.value("id").toString();
    t.name         = o.value("name").toString();
    t.audioPath    = o.value("audioPath").toString();
    t.templateName = o.value("templateName").toString();
    t.options      = o.value("options").toObject();
    t.createdAt    = o.value("createdAt").toString();
    t.enabled      = o.value("enabled").toBool(true);
    return t;
}

// ---------------------------------------------------------------------------
//  TemplateRecord
// ---------------------------------------------------------------------------
QJsonObject TemplateRecord::toJson() const {
    QJsonObject o;
    o["name"]        = name;
    o["description"] = description;
    o["options"]     = options;
    o["createdAt"]   = createdAt;
    return o;
}

TemplateRecord TemplateRecord::fromJson(const QJsonObject& o) {
    TemplateRecord t;
    t.name        = o.value("name").toString();
    t.description = o.value("description").toString();
    t.options     = o.value("options").toObject();
    t.createdAt   = o.value("createdAt").toString();
    return t;
}

// ---------------------------------------------------------------------------
//  TaskStore
// ---------------------------------------------------------------------------
TaskStore::TaskStore() {
    load();
}

QString TaskStore::dataDir() const {
    // 注意：设置了 ApplicationName 后，AppDataLocation 会展开成
    //   %APPDATA%/BeatWeaver/BeatWeaver Studio
    // 也就是"组织名/应用名"的两级结构。这个路径本身没问题，
    // 但用户在资源管理器里不容易找到，所以：
    //   1) 保证目录一定存在（mkpath）
    //   2) 主窗口状态栏把完整路径显示出来，方便直接复制
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(base);
    return base;
}

QString TaskStore::tasksFile() const {
    return dataDir() + "/tasks.json";
}

QString TaskStore::templatesFile() const {
    return dataDir() + "/templates.json";
}

void TaskStore::load() {
    // ---- 任务 ----
    QFile tf(tasksFile());
    if (tf.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(tf.readAll());
        tf.close();
        if (doc.isArray()) {
            tasks_.clear();
            for (const QJsonValue& v : doc.array()) {
                if (v.isObject()) {
                    tasks_.append(TaskRecord::fromJson(v.toObject()));
                }
            }
        }
    }

    // ---- 模板 ----
    QFile mf(templatesFile());
    if (mf.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(mf.readAll());
        mf.close();
        if (doc.isArray()) {
            templates_.clear();
            for (const QJsonValue& v : doc.array()) {
                if (v.isObject()) {
                    templates_.append(TemplateRecord::fromJson(v.toObject()));
                }
            }
        }
    }

    // 首次运行：预置几个示例模板，方便用户直接套用
    if (templates_.isEmpty()) {
        auto mk = [](const QString& name, const QString& desc, const QJsonObject& opts) {
            TemplateRecord t;
            t.name        = name;
            t.description = desc;
            t.options     = opts;
            t.createdAt   = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
            return t;
        };

        QJsonObject a;
        a["rhythm"]   = true;
        a["path"]     = "polygon";
        a["speed"]    = false;
        a["twirl"]    = false;
        templates_.append(mk("跟着歌词走", "砖块跟着人声和乐器走，不按死板的拍子排", a));

        QJsonObject b;
        b["rhythm"]   = false;
        b["path"]     = "greedy";
        b["speed"]    = false;
        b["twirl"]    = false;
        templates_.append(mk("稳稳的拍子", "每拍一块砖，节奏最规整，适合新手", b));

        QJsonObject c;
        c["rhythm"]   = false;
        c["path"]     = "polygon";
        c["speed"]    = false;
        c["twirl"]    = true;
        c["special"]  = true;
        templates_.append(mk("花式绕圈", "砖块绕着几何图形转，带旋转效果", c));

        saveTemplates();
    }
}

void TaskStore::saveTasks() {
    QJsonArray arr;
    for (const TaskRecord& t : tasks_) {
        arr.append(t.toJson());
    }
    QFile f(tasksFile());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        lastError_ = "无法写入任务文件: " + tasksFile();
        return;
    }
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    f.close();
}

void TaskStore::saveTemplates() {
    QJsonArray arr;
    for (const TemplateRecord& t : templates_) {
        arr.append(t.toJson());
    }
    QFile f(templatesFile());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        lastError_ = "无法写入模板文件: " + templatesFile();
        return;
    }
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    f.close();
}

void TaskStore::addTask(const TaskRecord& t) {
    tasks_.append(t);
    saveTasks();
}

void TaskStore::removeTask(const QString& id) {
    for (int i = 0; i < tasks_.size(); ++i) {
        if (tasks_[i].id == id) {
            tasks_.removeAt(i);
            saveTasks();
            return;
        }
    }
}

void TaskStore::updateTask(const TaskRecord& t) {
    for (int i = 0; i < tasks_.size(); ++i) {
        if (tasks_[i].id == t.id) {
            tasks_[i] = t;
            saveTasks();
            return;
        }
    }
}

void TaskStore::addTemplate(const TemplateRecord& t) {
    // 同名则覆盖
    for (int i = 0; i < templates_.size(); ++i) {
        if (templates_[i].name == t.name) {
            templates_[i] = t;
            saveTemplates();
            return;
        }
    }
    templates_.append(t);
    saveTemplates();
}

void TaskStore::removeTemplate(const QString& name) {
    for (int i = 0; i < templates_.size(); ++i) {
        if (templates_[i].name == name) {
            templates_.removeAt(i);
            saveTemplates();
            return;
        }
    }
}

TemplateRecord TaskStore::findTemplate(const QString& name) const {
    for (const TemplateRecord& t : templates_) {
        if (t.name == name) {
            return t;
        }
    }
    return TemplateRecord();
}

// ---------------------------------------------------------------------------
//  选项定义：中文大白话 + 稳定英文 key
// ---------------------------------------------------------------------------
const QList<OptionDef>& optionDefinitions() {
    static QList<OptionDef> defs;

    if (!defs.isEmpty()) {
        return defs;
    }

    // ---- 1. 怎么排砖 ----
    {
        OptionDef d;
        d.key   = "rhythm";
        d.label = "让砖块跟着音乐走";
        d.hint  = "勾上后，砖块密度会跟着歌词和乐器变化，不再是一成不变的每拍一块。"
                  "（节奏点按人声音节和乐器音符自动识别，无需额外设置）";
        defs.append(d);
    }

    // ---- 2. 砖块怎么拐弯 ----
    {
        OptionDef d;
        d.key   = "path";
        d.label = "让砖块走出好看的形状";
        d.hint  = "不勾就是最普通的走法；勾上后砖块会绕成图形";
        {
            SubOption s;
            s.key          = "pathMode";
            s.label        = "形状风格";
            s.kind         = SubOption::Combo;
            s.choices      = QStringList{"普通走法（直来直去）", "几何绕圈（三角形、方形等）",
                                         "螺旋收紧（越绕越紧）"};
            s.defaultValue = "几何绕圈（三角形、方形等）";
            s.hint         = "几何绕圈最像正经谱面，普通走法最快";
            d.subs.append(s);
        }
        defs.append(d);
    }

    // ---- 3. 难度 ----
    {
        OptionDef d;
        d.key   = "difficulty";
        d.label = "难度档位";
        d.hint  = "1 最简单，20 最难；默认 7 适合大多数人";
        {
            SubOption s;
            s.key          = "level";
            s.label        = "难度";
            s.kind         = SubOption::Spin;
            s.defaultValue = "7";
            s.hint         = "1~20，数字越大砖越密、拐弯越急";
            d.subs.append(s);
        }
        defs.append(d);
    }

    // ---- 4. 变速 ----
    {
        OptionDef d;
        d.key   = "speed";
        d.label = "中途加速或减速";
        d.hint  = "会让音乐某几段突然变快或变慢；不熟悉的话建议不勾";
        defs.append(d);
    }

    // ---- 5. 旋转 ----
    {
        OptionDef d;
        d.key   = "twirl";
        d.label = "加一些旋转";
        d.hint  = "砖块会多转一圈，看起来更花哨";
        defs.append(d);
    }

    // ---- 6. 长按 ----
    {
        OptionDef d;
        d.key   = "hold";
        d.label = "穿插长按";
        d.hint  = "有些砖需要一直按住不放，会增加变化";
        defs.append(d);
    }

    // ---- 7. 整理 ----
    {
        OptionDef d;
        d.key   = "tidy";
        d.label = "自动整理谱面";
        d.hint  = "把过多的直线段打断成有变化的转角，谱面读起来更有起伏。"
                  "（整理前后总时长完全不变，不会影响节奏对齐）";
        defs.append(d);
    }

    // ---- 8. AI 加入特效 ----
    {
        OptionDef d;
        d.key   = "aiEffects";
        d.label = "让 AI 加特效";
        d.hint  = "AI 会看谱面的段落结构，在重拍和副歌处放镜头、滤镜、闪白等效果";
        {
            SubOption s;
            s.key     = "aiEffectIntensity";
            s.label   = "特效多到什么程度";
            s.kind    = SubOption::Combo;
            s.choices = QStringList{"极少", "较少", "适中", "较多", "极多", "视觉盛宴"};
            s.defaultValue = "适中";
            s.hint    = "「极少」几乎感觉不到；「视觉盛宴」拉满，各种特效轮番上";
            d.subs.append(s);
        }
        {
            SubOption s;
            s.key          = "aiEffectRounds";
            s.label        = "让 AI 做几轮";
            s.kind         = SubOption::Spin;
            s.defaultValue = "2";
            s.hint         = "多轮会反复补充，1~5 轮；轮数越多特效越密、耗时越长";
            d.subs.append(s);
        }
        defs.append(d);
    }

    // ---- 9. AI 谱面整理 ----
    {
        OptionDef d;
        d.key   = "aiTidy";
        d.label = "让 AI 整理谱面";
        d.hint  = "AI 找出节奏平淡、连续同方向过长的区间，做针对性改写";
        {
            SubOption s;
            s.key          = "aiTidyRounds";
            s.label        = "让 AI 做几轮";
            s.kind         = SubOption::Spin;
            s.defaultValue = "2";
            s.hint         = "多轮会反复检查，1~5 轮";
            d.subs.append(s);
        }
        defs.append(d);
    }

    // ---- 10. AI 谱面优化 ----
    {
        OptionDef d;
        d.key   = "aiOptimize";
        d.label = "让 AI 优化谱面";
        d.hint  = "AI 让强弱对比更明显：副歌加强、主歌克制，让整首更有起伏";
        {
            SubOption s;
            s.key          = "aiOptimizeRounds";
            s.label        = "让 AI 做几轮";
            s.kind         = SubOption::Spin;
            s.defaultValue = "2";
            s.hint         = "多轮会反复打磨，1~5 轮";
            d.subs.append(s);
        }
        defs.append(d);
    }

    // ---- 11. AI 额外要求 ----
    {
        OptionDef d;
        d.key   = "aiExtra";
        d.label = "给 AI 提额外要求";
        d.hint  = "用大白话写下你想要的效果，AI 会照着做";
        {
            SubOption s;
            s.key          = "aiExtraText";
            s.label        = "你的要求";
            s.kind         = SubOption::Text;
            s.defaultValue = "";
            s.hint         = "例如：副歌部分多放镜头旋转；间奏安静一点不要特效";
            d.subs.append(s);
        }
        defs.append(d);
    }

    return defs;
}

}  // namespace bw




