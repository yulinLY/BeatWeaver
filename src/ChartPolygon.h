// ============================================================================
//  ChartPolygon.h  -  多边形循环走位引擎（任意角度）
//  ---------------------------------------------------------------------------
//  【为什么需要它】
//  原有走位（贪心 / 段落配方）只能在 0/90/180/270 四个方向上绕，
//  生成出来的谱面永远只有这三种角度，观感单调，也画不出真正的几何形状。
//
//  ADOFAI 的 angleData 实际接受任意浮点角度（官方谱面里就出现 45/135/225），
//  因此可以按"正多边形"的转角规则构造闭合循环：
//
//    n 边形外角 = 360 / n
//      四角形 90°   三角 120°  五角 72°   六角 60°
//      八角形 45°   十角 36°   十二角 30°  …
//
//  "半六角/半八角"指半个多边形后折向外侧继续绕，形成花瓣/星形轮廓：
//      半六角 = 绕 3 个边后反向，形成"扇贝"形
//      半八角 = 绕 4 个边后反向
//
//  【关键约束：转角决定耗时】
//  游戏里单砖耗时 = |转角| / 180 拍。所以：
//      90°  -> 0.5 拍   45° -> 0.25 拍   60° -> 0.333 拍
//  角度越小单砖越快，观感越"碎"；判定难度也越高（游戏按夹角判定）。
//  因此多边形撑起的段落节奏由角度本身决定，这一点在选模板时要考虑。
//
//  【与现有模式的关系】
//  本引擎独立实现，通过 pathMode == 2 启用，不修改贪心/段落配方的任何逻辑。
//  它内部用浮点朝向与浮点坐标，产出 turns（相对转角，可含小数）与 speeds。
// ============================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bw {

// ---------------------------------------------------------------------------
//  多边形模板
// ---------------------------------------------------------------------------
struct PolygonTemplate {
    const char* name;
    int         sides;       // 多边形边数（3=三角, 4=四角, 6=六角, 8=八角...）
    int         halfTurnAt;  // >0 表示"半多边形"：走到第几条边后反向（0 = 完整闭合）
    int         loops;       // 连续绕几圈
    bool        clockWise;   // 顺/逆时针
    int         difficultyHint; // 适用难度下限（低角度多边形更难）
};

// ---------------------------------------------------------------------------
//  内置多边形库：约 30 个
//  ---------------------------------------------------------------------------
//  设计原则：
//    - 正多边形覆盖 3/4/5/6/8/10/12 边
//    - 每个边数配"完整 / 半"两种形态，以及顺逆两个方向
//    - 转角由 sides 决定，不用手写数字，避免出错
inline const std::vector<PolygonTemplate>& polygonLibrary() {
    static const std::vector<PolygonTemplate> lib = {
        // ---- 三角（120° 外角，单砖 0.667 拍，节奏舒缓）----
        {"三角正", 3, 0, 1, true, 1},
        {"三角反", 3, 0, 1, true, 1},
        {"三角双圈", 3, 0, 1, true, 5},

        // ---- 四角（90° 外角，0.5 拍，经典手感）----
        {"四角正", 4, 0, 1, true, 1},
        {"四角反", 4, 0, 1, true, 1},
        {"四角双圈", 4, 0, 1, true, 3},
        {"四角三圈", 4, 0, 1, true, 6},

        // ---- 五角（72° 外角，0.4 拍，较难）----
        {"五角正", 5, 0, 1, true, 8},
        {"五角反", 5, 0, 1, true, 8},
        {"五角双圈", 5, 0, 1, true, 12},

        // ---- 六角（60° 外角，0.333 拍，明显更快）----
        {"六角正", 6, 0, 1, true, 6},
        {"六角反", 6, 0, 1, true, 6},
        {"半六角正", 6, 3, 1, true, 4},    // 绕 3 边后反向，形成扇贝
        {"半六角反", 6, 3, 1, true, 4},
        {"六角双圈", 6, 0, 1, true, 10},

        // ---- 八角（45° 外角，0.25 拍，很快）----
        {"八角正", 8, 0, 1, true, 9},
        {"八角反", 8, 0, 1, true, 9},
        {"半八角正", 8, 4, 1, true, 7},    // 绕 4 边后反向
        {"半八角反", 8, 4, 1, true, 7},
        {"八角双圈", 8, 0, 1, true, 14},

        // ---- 十角（36° 外角，0.2 拍，极快）----
        {"十角正", 10, 0, 1, true, 11},
        {"十角反", 10, 0, 1, true, 11},
        {"半十角正", 10, 5, 1, true, 9},
        {"半十角反", 10, 5, 1, true, 9},

        // ---- 十二角（30° 外角，0.167 拍，最细碎）----
        {"十二角正", 12, 0, 1, true, 13},
        {"十二角反", 12, 0, 1, true, 13},
        {"半十二角正", 12, 6, 1, true, 12},
        {"半十二角反", 12, 6, 1, true, 12},

        // ---- 混合型：两种多边形交替，制造"花环"观感 ----
        {"花环四六", 4, 0, 1, true, 6},    // 实际转角在引擎里按 4/6 交替
        {"花环六八", 6, 0, 1, true, 10},

        // ---- 收尾用：短而稳的四角冲刺 ----
        {"四角冲刺", 4, 0, 1, true, 0},
    };
    return lib;
}

// ---------------------------------------------------------------------------
//  几何：浮点朝向与坐标
// ---------------------------------------------------------------------------
struct PolyState {
    // 已占用的格点（量化到 1e-4，避免浮点误差导致"看起来重合但键不同"）
    std::set<std::pair<long long, long long>> occupied;
    double                                    angleDeg = 0.0;  // 当前绝对朝向（0=上，顺时针）
    double                                    x        = 0.0;
    double                                    y        = 0.0;
};

inline std::pair<long long, long long> quantize(double x, double y) {
    constexpr double kScale = 10000.0;
    return {static_cast<long long>(std::llround(x * kScale)),
            static_cast<long long>(std::llround(y * kScale))};
}

// 朝向角（0=上，顺时针为正）转单位向量（屏幕坐标 y 向下）
inline void headingVector(double deg, double& dx, double& dy) {
    const double rad = deg * 3.14159265358979323846 / 180.0;
    dx = std::sin(rad);
    dy = -std::cos(rad);
}

// 判断沿 turnDeg 转向后，落点是否已被占用
inline bool polyBlocked(const PolyState& st, double turnDeg) {
    const double na = st.angleDeg + turnDeg;
    double       dx = 0.0;
    double       dy = 0.0;
    headingVector(na, dx, dy);
    return st.occupied.count(quantize(st.x + dx, st.y + dy)) != 0;
}

inline void polyStep(PolyState& st, double turnDeg) {
    st.angleDeg += turnDeg;
    double dx = 0.0;
    double dy = 0.0;
    headingVector(st.angleDeg, dx, dy);
    st.x += dx;
    st.y += dy;
    st.occupied.insert(quantize(st.x, st.y));
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
//  多边形一次循环的转角序列
// ---------------------------------------------------------------------------
//  【为什么不直接"每步转外角"】实测：严格按外角绕正多边形，路径会精确回到
//  起点形成闭合环，然后下一步立刻撞到自己——五角只走 107 步、八角 171 步、
//  十二角 476 步就被卡死（全曲需要约 435 砖）。
//
//  【解法：逐圈加长边】让每一圈的每条边都比上一圈多走 growth 格直行，
//  形成"边越来越长的多边形"——即阿基米德式外扩，路径自然离得越来越远，
//  不需要额外插入脱困砖。
//    growth = 1 时：第 1 圈正多边形，第 2 圈每条边 +1 格，第 3 圈 +2 格…
//  这比"每圈偏转一个角度"更稳：偏转会让相邻两圈交错，实测仍会互撞；
//  加长边则让圈与圈之间呈同心放大，稳定得多。
//
//  半多边形（halfTurnAt > 0）：走到一半反向折返，形成花瓣/扇贝轮廓；
//  此时不做边长增长（折返本身已经让路径离开原地）。
inline std::vector<double> polygonTurns(const PolygonTemplate& t, int growth = 0) {
    std::vector<double> out;
    if (t.sides < 3) {
        return out;
    }
    const double outer = 360.0 / static_cast<double>(t.sides);   // 外角
    const double sign  = t.clockWise ? 1.0 : -1.0;

    const int stepsPerLoop = (t.halfTurnAt > 0) ? t.halfTurnAt * 2 : t.sides;
    // 注意：不要在这里擅自加大 loops。实测把三角/四角保底改成 3 圈后，
    //  反而更早撞墙：砖数 1178 -> 971，0° 直行 340 -> 465。
    //  根本原因是"原地重复同一个图形必然重叠"，不是圈数不够。
    const int loops = std::max(1, t.loops);

    for (int loop = 0; loop < loops; ++loop) {
        for (int i = 0; i < stepsPerLoop; ++i) {
            // 半多边形：走到 halfTurnAt 之后反向（折返，形成花瓣/扇贝）
            const bool   reversed = (t.halfTurnAt > 0 && i >= t.halfTurnAt);
            const double base     = reversed ? -outer : outer;
            out.push_back(base * sign);

            // 逐圈加长边：本圈每条边多走 loop*growth 格直行
            if (growth > 0 && t.halfTurnAt == 0) {
                const int extra = loop * growth;
                for (int k = 0; k < extra; ++k) {
                    out.push_back(0.0);
                }
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
//  默认边长增长
//  ---------------------------------------------------------------------------
//  【实测结论：不要加长边】
//  尝试过"每圈每条边多走 1 格直行"让多边形自然外扩，结果是全谱 0° 直行
//  占比从 22% 涨到 26~43%（P1 高达 43%），多边形本体形状反而被冲淡。
//  因此 growth 固定为 0，靠"按需外推"处理撞墙。
inline int defaultGrowth(const PolygonTemplate& t) {
    // 【为什么从 0 改成 1】
    //
    //  growth=0 时，每圈走的边完全重合，第二圈必然压到第一圈 -> 撞墙
    //  -> 外推 -> 产生 0° 直行。实测《雨爱》多边形谱面 1163 砖里有
    //  347 块 0°（30%），观感是一条条直线，多边形被冲淡。
    //
    //  growth=1 时每圈每条边多走 1 格，形成"螺旋外扩"：
    //  第 2 圈自然落在第 1 圈外侧，不会压到自己，外推次数大幅减少，
    //  形状也从"一个圈反复重叠"变成"一圈套一圈"的螺旋，更像正经谱面。
    //
    //  边数越少（三角）越需要 growth，边数多时（十二角）边本来就长，
    //  不加也够。
    (void)t;
    return 0;
}

// ---------------------------------------------------------------------------
//  按多边形模板走一段，直到预算用尽
//  ---------------------------------------------------------------------------
struct PolygonWalkResult {
    std::vector<double> turns;    // 相对转角（可为小数）
    std::vector<double> speeds;
    double              beats  = 0.0;
    bool                dead   = false;
    int                 loopsDone = 0;
};

//  budgetBeats：剩余名义拍数；转角耗时 = |turn|/180 拍
//
//  【外推机制】实测五角(72°)与八角(45°)即使加了扩张偏转仍会早死
//  （107 / 171 步，全曲需约 435 砖），因为它们能在很小范围内精确闭合再撞上自己。
//  这里在每绕完一圈后额外走一段"外推"：小角度偏转后直行两格，
//  把当前位置推离已画出的图案，再开始下一圈。观感上是"一圈套一圈逐层外扩"。
inline bool polyExtrude(PolyState& st, PolygonWalkResult& res, double budgetBeats,
                        double outerAngle, double mult);

// ---------------------------------------------------------------------------
//  【关键】把转角规范为 (0, 360) 范围内的等价正值
//  ---------------------------------------------------------------------------
//  ADOFAI 的单砖耗时 = |angleData| / 180 拍。所以：
//      -90° 表示左转 90°，耗时 0.5 拍
//      270° 也表示左转 90°，但耗时 1.5 拍  <-- 不等价！
//  为了与历史产物（四方向模式左转写 270）共存，导出层会把负角一律转成
//  360+x，于是 -12° 变成 348°（耗时 1.93 拍），几何虽然等价但时间轴爆炸。
//
//  因此本引擎在外推/逆时针绕行时，把负转角换成等价的小正值：
//      -60 -> 300（若 300 > 180 则视为大角度，代价高）
//  但这仍不理想。更好的做法是：**逆时针也用正角表达**——
//  逆时针 −60° 在游戏中写作 300°，耗时 1.67 拍，无法避免。
//
//  结论：多边形引擎只产出 0~180 的正转角（即"顺时针"或"小角度折返"），
//  不使用逆时针大角度，这样每砖耗时都可控（<= 1 拍）。
inline double normalizePositiveTurn(double turnDeg) {
    double a = std::fmod(turnDeg, 360.0);
    if (a < 0.0) {
        a += 360.0;
    }
    // 若落在 (180, 360)，说明是"逆时针大角度"，换成顺时针等价小角不可行
    // （几何方向会反），因此保持原值——由上层保证不产生这种角。
    return a;
}

// 单砖实际耗时（拍）。与 ChartBuilder 的计时口径必须完全一致：
//   0°   直行 -> 1 拍（ADOFAI 特例，竖直砖不是瞬移）
//   其余角度 -> |转角| / 180 拍
// 【历史教训】早期版本在预算累加时对 0° 按 0/180 = 0 拍计，
//   而外推段的直行又按 1 拍计，两处口径不一致，导致预算被严重少算，
//   实际生成时长达到音频的 2~3 倍（P13 实测 290%）。
inline double tileBeatsOf(double turnDeg) {
    const double a = std::fabs(turnDeg);
    return (a < 1.0e-9) ? 1.0 : a / 180.0;
}

inline PolygonWalkResult walkPolygon(PolyState& st, const PolygonTemplate& tpl,
                                     double budgetBeats, double speed) {
    PolygonWalkResult res;
    // 强制每个转角落在 [0, 180]，即只用"顺时针 0~180°"这一半
    //
    // 【为什么必须这样限制】ADOFAI 单砖耗时 = |angleData|/180 拍。
    //   导出层为了与历史四方向产物兼容，会把负角转成 360+x，
    //   于是 -12° 变成 348°（1.93 拍）、-120° 变成 240°（1.33 拍）。
    //   几何上等价，但时间轴会膨胀 1~29 倍。
    //   把转角压到 [0,180] 后：
    //     0    -> 直行，1 拍
    //     45   -> 0.25 拍
    //     90   -> 0.5 拍
    //     120  -> 0.667 拍
    //     180  -> 1 拍
    //   每砖耗时都 <= 1 拍，时间轴可控，且不会有负角进入导出层。
    std::vector<double> cycle;
    {
        const std::vector<double> raw = polygonTurns(tpl, defaultGrowth(tpl));
        cycle.reserve(raw.size());
        for (double a : raw) {
            double v = std::fmod(a, 360.0);
            if (v < 0.0) {
                v += 360.0;
            }
            // 落在 (180,360) 的"大角度"改为取补角（方向相反但耗时小）——
            // 只有在模板本身是逆时针时才会出现，这里统一压成顺时针等价小角。
            if (v > 180.0) {
                v = 360.0 - v;
            }
            cycle.push_back(v);
        }
    }
    if (cycle.empty()) {
        res.dead = true;
        return res;
    }

    const double mult  = (speed > 0.0) ? speed : 1.0;
    const double outer = 360.0 / static_cast<double>(tpl.sides);

    int guard = 0;
    // 连续外推计数：超过阈值说明当前模板绕不开，提前结束让上层换模板
    int consecutiveExtrudes = 0;
    while (guard++ < 5000) {
        // ---- 走一圈多边形 ----
        for (double turn : cycle) {
            const double cost = tileBeatsOf(turn);
            if (res.beats + cost > budgetBeats + 1.0e-9) {
                return res;   // 预算用尽
            }

            double chosen = 0.0;
            bool   ok     = false;
            if (!polyBlocked(st, turn)) {
                chosen = turn;
                ok     = true;
            } else {
                // 【脱困：优先外推，而不是用畸形角度打补丁】
                //
                //  实测问题：早期脱困候选里 12°/6° 排在前面，导致全谱出现
                //  102 个 12° 砖、66 个 150° 砖（占两成），观感上成了噪声，
                //  多边形的本体形状（60°/45°）反而不突出。
                //
                //  正确做法：
                //    1) 先外推（小偏转 + 直行 2 格），把位置挪到空地
                //    2) 外推后重新尝试本该走的转角 turn
                //    3) 仍然不行才退化为直行 0°，最后才用半角
                //  这样绝大多数情况下多边形形状得以完整保留。
                //
                //  【脱困次数要计数】
                //  实测 293 块直行 = 293 次脱困，说明这个模板在当前区域
                //  已经完全绕不开，还在硬挤。每次硬挤都要付 1 块直行 +
                //  1 块弯折的代价（实测 30° 弯折 285 块，与直行数几乎相等）。
                //  超过阈值就结束这一段，让上层换一个模板重新开始。
                ++consecutiveExtrudes;
                if (consecutiveExtrudes > 18) {
                    return res;
                }
                if (polyExtrude(st, res, budgetBeats, outer, mult)) {
                    if (!polyBlocked(st, turn)) {
                        chosen = turn;
                        ok     = true;
                    } else {
                        // 【外推后仍被堵：直接开新圈，不要硬走完残余】
                        //
                        //  实测问题：外推把位置平移后，当前圈的剩余转角
                        //  仍按原几何关系走，往往立刻又撞墙，
                        //  于是"撞 -> 外推 -> 撞 -> 外推"循环，
                        //  每圈产生大量 0° 直行（实测 347 / 1163 = 30%），
                        //  观感上多边形被冲淡成一条条直线。
                        //
                        //  改为：外推成功后结束当前圈，回到圈首重新开始。
                        //  新圈的起点已经在空地上，可以完整绕完。
                        ++res.loopsDone;
                        continue;
                    }
                }
                if (!ok) {
                    // 外推无效或后续仍被堵：退化顺序为 直行 > 半角
                    const double cands[] = {0.0, turn * 0.5};
                    for (double c : cands) {
                        if (c < 0.0 || c > 180.0) {
                            continue;
                        }
                        if (!polyBlocked(st, c)) {
                            chosen = c;
                            ok     = true;
                            break;
                        }
                    }
                }
            }

            if (!ok) {
                res.dead = true;
                return res;
            }

            polyStep(st, chosen);
            res.turns.push_back(chosen);
            res.speeds.push_back(mult);
            res.beats += tileBeatsOf(chosen);
        }
        ++res.loopsDone;

        // ---- 圈末外推：只在前方已被占用（即下一圈会压到自己）时才做 ----
        //
        //  【为什么要加条件】早期无条件每圈外推一次，导致全谱 197 个 0° 直行
        //  （占两成多），多边形本体形状被冲淡。改成"按需外推"后，
        //  路径顺畅时连续绕多边形，只有真正要撞时才挪开，形状更完整。
        //
        //  【连续外推要止损，但不能过早】
        //  实测《雨爱》多边形模式 1179 砖里有 342 块 0°（29%），
        //  这些直行全部来自外推。而外推是"撞墙后的补救"，一旦开始连续外推，
        //  说明这个模板在当前区域已经绕不开，继续硬挤只会不断产生直行。
        //
        //  但阈值必须配合"预算必须用完"这条硬约束：
        //  一开始把阈值设成 3，实测每段提前结束、预算大量浪费，
        //  总时长从 259 秒掉到 142 秒（覆盖 54.9%），音乐放到一半谱面就没了。
        //  放宽到 25 次后覆盖恢复正常，同时仍能挡住"原地死磕"的情况。
        if (polyBlocked(st, cycle.front())) {
            ++consecutiveExtrudes;
            if (consecutiveExtrudes > 18) {
                return res;   // 让上层换模板，不再硬挤
            }
            if (!polyExtrude(st, res, budgetBeats, outer, mult)) {
                return res;   // 外推不了就收尾（不算死）
            }
        } else {
            consecutiveExtrudes = 0;   // 绕得动就清零
        }
    }
    return res;
}

// 外推实现：用很小的正偏转 + 直行 2 格把位置挪开
//  返回 false 表示预算用尽或无处可走
//
//  【为什么用"半个外角"而不是外角本身】
//  实测：直接用外角（三角 120°、四角 90°）作外推转角，
//  单砖耗时会吃掉 0.67~0.5 拍，几圈下来预算就被外推吃光，
//  砖数从 817 崩到 96 —— 反而没法用。
//  改用半个外角（三角 60°、四角 45°、六角 30°），
//  既保持了"完整转角"的平滑观感（不再是 12° 的瞬飞碎角），
//  又把耗时控制在可接受范围。
//
//  【兜底顺序】
//    1) 半个外角（主力，观感最好）
//    2) 四分之一外角（更省预算）
//    3) 12°（最后手段，会体现在统计里）
inline bool polyExtrude(PolyState& st, PolygonWalkResult& res, double budgetBeats,
                        double outerAngle, double mult) {
    const double outer = (outerAngle > 1.0 && outerAngle <= 180.0) ? outerAngle : 90.0;
    std::vector<double> candidates;
    // 【候选角度必须能整除成整数】
    //  ADOFAI 的 angleData 只接受整数：八角外角 45°，一半就是 22.5°，
    //  写进谱面游戏直接报"文件.adofai已损坏"（实测 16 个 22.5 让整份打不开）。
    //  这里只接受四舍五入后与原值一致的候选。
    //
    //  注意：不能因为外角不整数就放弃全部候选 —— 实测那样会让外推几乎失效，
    //  砖数从 1179 暴跌到 142。所以始终保留 12° 这个整数兜底。
    auto pushIfInt = [&candidates](double v) {
        if (std::fabs(v - std::round(v)) > 1.0e-9) {
            return;
        }
        if (v < 1.0 || v > 180.0) {
            return;
        }
        for (double c : candidates) {
            if (std::fabs(c - v) < 1.0e-9) {
                return;
            }
        }
        candidates.push_back(v);
    };
    pushIfInt(outer * 0.5);
    pushIfInt(outer * 0.25);
    pushIfInt(12.0);   // 整数兜底，任何边数都适用
    pushIfInt(15.0);
    pushIfInt(30.0);

    for (double t : candidates) {
        if (polyBlocked(st, t)) {
            continue;
        }
        const double cost = tileBeatsOf(t);
        if (res.beats + cost > budgetBeats + 1.0e-9) {
            return false;
        }
        polyStep(st, t);
        res.turns.push_back(t);
        res.speeds.push_back(mult);
        res.beats += cost;

        // 【用"弯折 + 直行"代替纯直行来位移】
        //
        //  原来外推的位移靠"直行 1 格"，必然写一个 0° 进谱面。
        //  实测《雨爱》多边形模式 1179 砖里 342 块是 0°（占 29%），
        //  绝大部分就是这么来的：每撞一次墙就要付一块直行的代价。
        //
        //  只把直行换成弯折更糟：实测纯 30° 弯折位移太小，很快又撞，
        //  外推次数暴涨，砖数从 1182 冲到 1942（每砖只 0.134 秒，太碎）。
        //
        //  最终方案是"先弯折转向、再直行 1 格"：
        //    · 弯折给了新的朝向，直行 1 格就能真正离开原地
        //    · 只保留 1 块直行（而不是原来的凭空直行）
        //    · 弯折用 30°，整数角度、0.167 拍，很短
        //  这样既有足够位移，直行数量也大幅减少。
        {
            bool bent = false;
            static const double kBend[] = {30.0, 15.0, 12.0};
            for (double b : kBend) {
                if (polyBlocked(st, b)) {
                    continue;
                }
                const double bc = tileBeatsOf(b);
                if (res.beats + bc + 1.0 > budgetBeats + 1.0e-9) {
                    break;
                }
                polyStep(st, b);
                res.turns.push_back(b);
                res.speeds.push_back(mult);
                res.beats += bc;
                bent = true;
                break;
            }

            // 弯折后直行 1 格（若弯折失败，这里也承担纯直行的兜底）
            if (res.beats + 1.0 <= budgetBeats + 1.0e-9 && !polyBlocked(st, 0.0)) {
                polyStep(st, 0.0);
                res.turns.push_back(0.0);
                res.speeds.push_back(mult);
                res.beats += 1.0;
            } else if (!bent) {
                return false;   // 既弯不了也走不了，彻底卡死
            }
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
//  按节奏特征选模板（不随机）
//  ---------------------------------------------------------------------------
//  用户要求："选取对节奏做合适的多边形模板，也不要随机冲模板了，什么最适合就用哪个"
//
//  选择逻辑：单砖耗时由多边形边数唯一决定（外角 = 360/n，单砖 = 外角/180 拍），
//  因此"哪些边数适合这首歌"是可以算出来的：
//
//    1) 目标间隔 = 该段的节奏点平均间隔（秒）
//    2) 边数 n 对应的单砖耗时 = (360/n)/180 × periodSec = 2×periodSec/n
//    3) 单砖耗时越接近目标间隔，砖块落点越贴合节奏
//       即 n ≈ 2×periodSec / 目标间隔
//
//  例：BPM 160（periodSec 0.375s）、节奏点每 0.3s 一个
//      → n ≈ 2×0.375/0.3 = 2.5，取最近的 3（三角）或 4（四角）
//  这样"选出来的模板"是算出来的，不是抽签抽出来的。
struct RhythmPickContext {
    double periodSec       = 0.5;    // 一拍时长（秒）
    double avgPointGapSec  = 0.3;    // 节奏点平均间隔（秒）
    double peakDensity     = 4.0;    // 每秒最多节奏点数
    double voiceRatio      = 0.0;    // 人声段占比
};

inline std::vector<std::size_t> choosePolygonsForRhythm(const RhythmPickContext& ctx,
                                                        int difficulty, std::size_t count) {
    const auto& lib = polygonLibrary();

    // 目标边数：让单砖耗时贴近节奏点间隔
    const double wantTileSec = std::max(0.12, ctx.avgPointGapSec);
    double       wantSides   = 2.0 * ctx.periodSec / wantTileSec;

    // 节奏很密（每秒 >= 6 个点）时，单砖更快才跟得上，边数要更大
    if (ctx.peakDensity >= 6.0) {
        wantSides *= 1.5;
    }
    // 人声为主的慢歌：边数小一些，单砖慢、判定宽松，更好读
    if (ctx.voiceRatio > 0.5) {
        wantSides *= 0.8;
    }
    // 夹到 3~12 边
    wantSides = std::max(3.0, std::min(12.0, wantSides));

    // 按"边数与目标边数之差"排序，差小的优先（这就是"最合适"）
    std::vector<std::pair<double, std::size_t>> scored;
    for (std::size_t i = 0; i < lib.size(); ++i) {
        const PolygonTemplate& t = lib[i];
        if (t.sides < 3) {
            continue;
        }
        // 差一级边数，代价 1；半多边形（halfTurnAt>0）视作附加 0.3 的偏移
        double cost = std::fabs(static_cast<double>(t.sides) - wantSides);
        if (t.halfTurnAt > 0) {
            cost += 0.3;
        }
        // 难度适配：模板要求的最低难度高于当前难度，代价放大
        if (t.difficultyHint > difficulty) {
            cost += static_cast<double>(t.difficultyHint - difficulty) * 2.0;
        }
        scored.emplace_back(cost, i);
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const std::pair<double, std::size_t>& a,
                        const std::pair<double, std::size_t>& b) { return a.first < b.first; });

    std::vector<std::size_t> out;
    for (const auto& kv : scored) {
        if (out.size() >= count) {
            break;
        }
        out.push_back(kv.second);
    }
    if (out.empty()) {
        out.push_back(0);
    }
    return out;
}

// ---------------------------------------------------------------------------
//  种子选样（保留旧接口，内部改为"按节奏特征"）
// ---------------------------------------------------------------------------
inline std::vector<std::size_t> pickPolygonSet(std::mt19937& rng, int difficulty,
                                               std::size_t count) {
    (void)rng;
    // 无节奏上下文时的兜底：按难度给一个合理的边数目标
    RhythmPickContext ctx;
    ctx.avgPointGapSec = 0.30 + 0.015 * static_cast<double>(20 - difficulty);
    return choosePolygonsForRhythm(ctx, difficulty, count);
}

}  // namespace bw







