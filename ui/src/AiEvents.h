// ============================================================================
//  AiEvents.h  -  AI 指令 -> ADOFAI 事件（按真实谱面字段严格生成）
//  ---------------------------------------------------------------------------
//  【为什么之前会"文件.adofai已损坏"】
//  我按"猜"的字段名生成事件，实测从真实谱面提取的字段清单后发现大量错误：
//
//    事件类型        我之前写的字段              真实谱面里的字段
//    ShakeScreen     strength, speed            intensity, intensityTo, intensityToDuration
//    MoveCamera      relativeTo, ease, eventTag position, rotation, zoom, angleOffset
//    AddFilter       存在                        **真实谱面里没有这个类型**
//    HallOfMirrors   存在                       **没有**
//    SetBackgroundColor 存在                    **没有**
//
//  写入了游戏不认识的字段和类型，整个谱面被判为损坏。
//
//  【现在的做法】
//  只生成下面这 5 种**在真实谱面里确认存在**的事件，
//  字段与真实样本逐字段一致，不多不少：
//
//    MoveCamera    floor, eventType, position[2], rotation, zoom, duration, angleOffset
//    Bloom         floor, eventType, threshold, intensity, duration, angleOffset
//    ShakeScreen   floor, eventType, intensity, intensityTo, intensityToDuration,
//                  duration, angleOffset
//    Flash         floor, eventType, color, opacity, duration, angleOffset
//    Twirl         floor, eventType
//
//  另外三条硬规则：
//    1) 同一 floor 只允许一条事件（同帧资源冲突会让游戏拒绝载入）
//    2) floor 必须在 [0, 砖数-1]
//    3) 事件总数按强度限流，避免叠加过多导致渲染问题
// ============================================================================
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <algorithm>

#include "AiFeatures.h"

namespace bw {

namespace aidetail {

// 颜色（6 位十六进制，不带 #）
inline QString safeColor(int idx) {
    static const char* kColors[] = {"ffffff", "ffd166", "06d6a0", "118ab2", "ef476f"};
    const int n = static_cast<int>(sizeof(kColors) / sizeof(kColors[0]));
    return QString::fromLatin1(kColors[((idx % n) + n) % n]);
}

}  // namespace aidetail

// ---------------------------------------------------------------------------
//  按强度计算事件数量上限
// ---------------------------------------------------------------------------
inline int maxEventsFor(EffectIntensity e, int tileCount) {
    int per100 = 2;
    switch (e) {
        case EffectIntensity::VeryLow:  per100 = 1;  break;
        case EffectIntensity::Low:      per100 = 2;  break;
        case EffectIntensity::Medium:   per100 = 3;  break;
        case EffectIntensity::High:     per100 = 5;  break;
        case EffectIntensity::VeryHigh: per100 = 8;  break;
        case EffectIntensity::Feast:    per100 = 12; break;
    }
    return std::max(2, tileCount * per100 / 100);
}

// ---------------------------------------------------------------------------
//  严格翻译：只产出真实谱面里确认存在的 5 种事件
// ---------------------------------------------------------------------------
inline QJsonArray translateStrict(const AiEditPlan& plan, double /*bpm*/, int tileCount,
                                  EffectIntensity intensity) {
    QJsonArray out;
    QJsonArray usedFloors;
    const int  limit = maxEventsFor(intensity, tileCount);
    int        colorSeq = 0;
    int        camSeq   = 0;

    auto floorUsed = [&usedFloors](int f) {
        for (const QJsonValue& v : usedFloors) {
            if (v.toInt() == f) {
                return true;
            }
        }
        return false;
    };

    for (const AiAction& a : plan.actions) {
        if (out.size() >= limit) {
            break;
        }
        if (a.from < 0 || a.from >= tileCount) {
            continue;
        }
        if (a.type != QStringLiteral("effect")) {
            continue;   // 砖块属性类指令不生成事件
        }

        const QStringList kinds = a.detail.split(QLatin1Char('|'), Qt::SkipEmptyParts);
        for (const QString& kRaw : kinds) {
            if (out.size() >= limit) {
                break;
            }
            const QString k = kRaw.trimmed();
            if (k.isEmpty() || floorUsed(a.from)) {
                continue;
            }

            QJsonObject ev;
            ev["floor"] = a.from;
            bool ok     = false;

            if (k.compare(QStringLiteral("MoveCamera"), Qt::CaseInsensitive) == 0) {
                // 真实字段：position[2], rotation, zoom, duration, angleOffset
                ev["eventType"] = "MoveCamera";
                QJsonArray pos;
                pos.append((camSeq % 2 == 0) ? 1.0 : -1.0);
                pos.append(0.5);
                ev["position"] = pos;
                ev["rotation"] = 0;
                ev["zoom"]     = 105;
                ev["duration"] = 3;
                ev["angleOffset"] = 0;
                ++camSeq;
                ok = true;
            } else if (k.compare(QStringLiteral("Bloom"), Qt::CaseInsensitive) == 0) {
                // 真实字段：threshold, intensity, duration, angleOffset
                ev["eventType"] = "Bloom";
                ev["threshold"] = 0.5;
                ev["intensity"] = 1.0;
                ev["duration"]  = 2;
                ev["angleOffset"] = 0;
                ok = true;
            } else if (k.compare(QStringLiteral("ShakeScreen"), Qt::CaseInsensitive) == 0) {
                // 真实字段：intensity, intensityTo, intensityToDuration, duration, angleOffset
                ev["eventType"]           = "ShakeScreen";
                ev["intensity"]           = 20;
                ev["intensityTo"]         = 0;
                ev["intensityToDuration"] = 0.5;
                ev["duration"]            = 1;
                ev["angleOffset"]         = 0;
                ok = true;
            } else if (k.compare(QStringLiteral("Flash"), Qt::CaseInsensitive) == 0 ||
                       k.compare(QStringLiteral("SetBackgroundColor"), Qt::CaseInsensitive) == 0) {
                // 真实字段：color, opacity, duration, angleOffset
                ev["eventType"] = "Flash";
                ev["color"]     = aidetail::safeColor(colorSeq++);
                ev["opacity"]   = 35;   // 0~100，高了刺眼
                ev["duration"]  = 1;
                ev["angleOffset"] = 0;
                ok = true;
            } else if (k.compare(QStringLiteral("Twirl"), Qt::CaseInsensitive) == 0 ||
                       k.compare(QStringLiteral("HallOfMirrors"), Qt::CaseInsensitive) == 0 ||
                       k.compare(QStringLiteral("AddFilter"), Qt::CaseInsensitive) == 0) {
                // 这三种真实谱面里没有对应事件，统一降级成最安全的 Twirl
                //   Twirl 只有 floor + eventType 两个字段，绝对不会写坏
                ev["eventType"] = "Twirl";
                ok = true;
            }

            if (!ok) {
                continue;   // 未知类型丢弃，绝不透传
            }
            usedFloors.append(a.from);
            out.append(ev);
        }
    }
    return out;
}

}  // namespace bw
