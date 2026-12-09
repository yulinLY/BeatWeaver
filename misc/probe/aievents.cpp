// ============================================================================
//  misc/probe/aievents.cpp  -  验证 AI 事件翻译的合规性
//  ---------------------------------------------------------------------------
//  不依赖 AI 服务：直接造一份"AI 可能给出的各种指令"，走严格翻译，
//  再用与游戏一致的规则校验产出的事件是否合法。
// ============================================================================
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

#include "AiEvents.h"

using namespace bw;

// 合法事件白名单（与游戏文档一致）
static bool isValidEvent(const QJsonObject& ev, int tileCount, QString* why) {
    const QString type = ev.value("eventType").toString();
    if (type.isEmpty()) {
        *why = "缺少 eventType";
        return false;
    }
    const int floor = ev.value("floor").toInt(-1);
    if (floor < 0 || floor >= tileCount) {
        *why = QStringLiteral("floor 越界: %1").arg(floor);
        return false;
    }

    static const QStringList kAllowed = {
        "MoveCamera", "SetBackgroundColor", "Bloom", "AddFilter", "HallOfMirrors",
        "ShakeScreen",
    };
    if (!kAllowed.contains(type)) {
        *why = QStringLiteral("非白名单类型: %1").arg(type);
        return false;
    }

    // 各类型的必填字段
    if (type == "MoveCamera") {
        if (!ev.contains("position") || !ev.value("position").isArray()) {
            *why = "MoveCamera 缺少 position";
            return false;
        }
        const double zoom = ev.value("zoom").toDouble(-1);
        if (zoom < 10 || zoom > 500) {
            *why = QStringLiteral("zoom 越界: %1").arg(zoom);
            return false;
        }
        // 关键：不允许出现第一版那种错误字段
        if (ev.contains("moveRelX") || ev.contains("moveRelY")) {
            *why = "MoveCamera 含非法字段 moveRel*";
            return false;
        }
    } else if (type == "SetBackgroundColor") {
        const QString c = ev.value("backgroundColor").toString();
        if (c.size() != 6) {
            *why = QStringLiteral("backgroundColor 非法: %1").arg(c);
            return false;
        }
    } else if (type == "Bloom") {
        const double th = ev.value("threshold").toDouble(-1);
        const double in = ev.value("intensity").toDouble(-1);
        if (th < 0 || th > 1 || in < 0 || in > 5) {
            *why = "Bloom 参数越界";
            return false;
        }
    } else if (type == "ShakeScreen") {
        const double st = ev.value("strength").toDouble(-1);
        if (st < 0 || st > 100) {
            *why = "ShakeScreen strength 越界";
            return false;
        }
    }
    return true;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    const int tileCount = 500;

    // ---- 造一份"AI 最可能给出的指令"，包含各种坏情况 ----
    AiEditPlan plan;
    plan.ok = true;

    auto add = [&plan](const QString& type, int from, int to, const QString& detail) {
        AiAction a;
        a.type   = type;
        a.from   = from;
        a.to     = to;
        a.detail = detail;
        plan.actions.append(a);
    };

    // 正常特效
    add("effect", 10, 10, "MoveCamera");
    add("effect", 30, 30, "Bloom");
    add("effect", 50, 50, "SetBackgroundColor");
    add("effect", 70, 70, "HallOfMirrors");
    // 同一 floor 重复（应去重）
    add("effect", 90, 90, "Bloom");
    add("effect", 90, 90, "ShakeScreen");
    // 第一版会出错的三类砖块属性（新版应全部丢弃）
    add("hold", 100, 100, "2");
    add("twirl", 110, 110, "");
    add("midspin", 120, 120, "");
    // AI 编造的类型（应丢弃）
    add("effect", 130, 130, "SuperAwesomeEffect");
    add("effect", 140, 140, "RandomThing");
    // 越界砖号（应丢弃）
    add("effect", 99999, 99999, "Bloom");
    add("effect", -5, -5, "Bloom");
    // 多类型组合
    add("effect", 200, 200, "AddFilter|Bloom");

    const QJsonArray events = translateStrict(plan, 160.0, tileCount, EffectIntensity::Medium);

    std::printf("输入指令 %d 条，产出事件 %zu 条\n", plan.actions.size(), events.size());
    std::printf("（强度适中，%d 砖，上限 %d 条）\n\n", tileCount,
                maxEventsFor(EffectIntensity::Medium, tileCount));

    int bad = 0;
    QJsonArray seenFloors;
    for (const QJsonValue& v : events) {
        const QJsonObject ev   = v.toObject();
        const int         fl   = ev.value("floor").toInt();
        const QString     type = ev.value("eventType").toString();

        QString why;
        if (!isValidEvent(ev, tileCount, &why)) {
            std::printf("  ✗ floor %-6d %-20s  %s\n", fl, type.toUtf8().constData(),
                        why.toUtf8().constData());
            ++bad;
            continue;
        }
        // 同 floor 只允许一条
        for (const QJsonValue& f : seenFloors) {
            if (f.toInt() == fl) {
                std::printf("  ✗ floor %-6d 重复出现\n", fl);
                ++bad;
            }
        }
        seenFloors.append(fl);

        // 输出字段集合，便于人工核对
        QStringList keys = ev.keys();
        keys.sort();
        std::printf("  ✓ floor %-6d %-20s [%s]\n", fl, type.toUtf8().constData(),
                    keys.join(',').toUtf8().constData());
    }

    std::printf("\n%s\n", bad == 0 ? "全部事件合规 ✔" : "存在非法事件 ✘");
    return bad == 0 ? 0 : 1;
}
