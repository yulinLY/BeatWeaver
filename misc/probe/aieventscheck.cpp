// ============================================================================
//  misc/probe/aieventscheck.cpp  -  验证 AI 事件翻译的合规性
//  ---------------------------------------------------------------------------
//  不调用真实 AI：直接构造"AI 可能返回的各种指令"，
//  走 translateStrict 翻译，再按 ADOFAI 真实字段规则逐条校验。
//  只要有一条不合规就报错。
// ============================================================================
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>

#include <cstdio>

#include "AiEvents.h"

using namespace bw;

// 真实谱面里确认存在的事件类型及其**完整字段集**（含 eventType/floor）
static const char* kAllowedFields[][12] = {
    {"floor", "eventType", "position", "rotation", "zoom", "duration", "angleOffset", nullptr},
    {"floor", "eventType", "threshold", "intensity", "duration", "angleOffset", nullptr},
    {"floor", "eventType", "intensity", "intensityTo", "intensityToDuration", "duration",
     "angleOffset", nullptr},
    {"floor", "eventType", "color", "opacity", "duration", "angleOffset", nullptr},
    {"floor", "eventType", nullptr},
};
static const char* kAllowedTypes[] = {"MoveCamera", "Bloom", "ShakeScreen", "Flash", "Twirl",
                                      nullptr};

static const char** fieldsFor(const QString& type) {
    if (type == "MoveCamera") return kAllowedFields[0];
    if (type == "Bloom") return kAllowedFields[1];
    if (type == "ShakeScreen") return kAllowedFields[2];
    if (type == "Flash") return kAllowedFields[3];
    if (type == "Twirl") return kAllowedFields[4];
    return nullptr;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    const int tileCount = 1163;

    AiEditPlan plan;
    plan.ok = true;
    auto add = [&plan](const QString& type, int from, const QString& detail) {
        AiAction a;
        a.type   = type;
        a.from   = from;
        a.to     = from;
        a.detail = detail;
        plan.actions.append(a);
    };

    // 覆盖各种情况
    add("effect", 10, "MoveCamera");
    add("effect", 20, "Bloom");
    add("effect", 30, "ShakeScreen");
    add("effect", 40, "Flash");
    add("effect", 50, "Twirl");
    add("effect", 60, "AddFilter");        // 降级为 Twirl
    add("effect", 70, "HallOfMirrors");    // 降级为 Twirl
    add("effect", 80, "SuperEffect");      // 未知 -> 丢弃
    add("effect", 90, "Bloom|Flash");      // 组合 -> 只取第一个（同 floor 去重）
    add("hold", 100, "2");                 // 砖块属性 -> 不过去
    add("twirl", 110, "");                 // 同上
    add("effect", -5, "Bloom");            // 越界 -> 丢弃
    add("effect", 99999, "Bloom");         // 越界 -> 丢弃

    const QJsonArray events = translateStrict(plan, 160.0, tileCount, EffectIntensity::High);

    std::printf("输入指令 %d 条，产出事件 %d 条\n\n", static_cast<int>(plan.actions.size()),
                static_cast<int>(events.size()));

    int bad = 0;
    QList<int> seen;
    for (const QJsonValue& v : events) {
        const QJsonObject ev   = v.toObject();
        const QString     type = ev.value("eventType").toString();
        const int         fl   = ev.value("floor").toInt(-1);
        QStringList       keys = ev.keys();
        keys.sort();

        // 1) 类型必须在白名单
        bool typeOk = false;
        for (int i = 0; kAllowedTypes[i]; ++i) {
            if (type == kAllowedTypes[i]) {
                typeOk = true;
                break;
            }
        }
        // 2) floor 范围
        const bool floorOk = (fl >= 0 && fl < tileCount);
        // 3) floor 唯一
        bool dup = false;
        for (int s : seen) {
            if (s == fl) {
                dup = true;
            }
        }
        seen.append(fl);
        // 4) 字段必须完全匹配真实谱面（不能多也不能少）
        bool fieldsOk = false;
        if (const char** allowed = fieldsFor(type)) {
            QStringList want;
            for (int i = 0; allowed[i]; ++i) {
                want << QString::fromLatin1(allowed[i]);
            }
            want.sort();
            fieldsOk = (want == keys);
            if (!fieldsOk) {
                std::printf("  期望字段: %s\n", want.join(',').toUtf8().constData());
            }
        }

        const bool ok = typeOk && floorOk && !dup && fieldsOk;
        if (!ok) {
            ++bad;
        }
        std::printf("  %s floor %-6d %-13s [%s]\n", ok ? "OK  " : "BAD ", fl,
                    type.toUtf8().constData(), keys.join(',').toUtf8().constData());
        if (!typeOk) std::printf("        ^ 类型不在白名单\n");
        if (!floorOk) std::printf("        ^ floor 越界\n");
        if (dup) std::printf("        ^ floor 重复\n");
        if (!fieldsOk) std::printf("        ^ 字段与真实谱面不一致\n");
    }

    std::printf("\n%s\n", bad == 0 ? "全部合规 ✔" : "存在不合规事件 ✘");
    return bad == 0 ? 0 : 1;
}

