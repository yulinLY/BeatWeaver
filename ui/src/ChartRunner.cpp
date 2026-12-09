// ============================================================================
//  ChartRunner.cpp  -  调用 BeatWeaverCLI.exe 的实现
// ============================================================================
#include "ChartRunner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

namespace bw {

namespace {

// 从界面选项里取字符串（找不到返回空）
QString optStr(const QJsonObject& o, const QString& key) {
    const QJsonValue v = o.value(key);
    return v.isString() ? v.toString() : QString();
}

bool optBool(const QJsonObject& o, const QString& key) {
    return o.value(key).toBool(false);
}

int optInt(const QJsonObject& o, const QString& key, int defVal) {
    const QJsonValue v = o.value(key);
    return v.isDouble() ? v.toInt() : defVal;
}

}  // namespace

ChartRunner::ChartRunner(QObject* parent) : QObject(parent) {
    // 默认：BeatWeaverCLI.exe 与 BeatWeaver.exe 同目录
    exePath_ = QDir(QCoreApplication::applicationDirPath()).filePath("BeatWeaverCLI.exe");
}

void ChartRunner::setExecutable(const QString& path) {
    exePath_ = path;
}

// ---------------------------------------------------------------------------
//  选项 -> 命令行参数
// ---------------------------------------------------------------------------
//  界面上勾的每一项都要映射到 CLI 的真实开关，不能漏：
//    rhythm   -> --rhythm
//    path     -> --path=polygon|template|greedy
//    difficulty -> -d P7
//    twirl/hold/midspin/speed -> --special + 各自的开关（CLI 要求 --special 总开关）
//    effects  -> --effects
//  tidy 现在有 CLI 开关（--tidy，默认开启）。
QStringList ChartRunner::buildArgs(const RunRequest& req) {
    QStringList a;

    a << "-i" << req.inputPath;
    a << "-o" << req.outputPath;
    // 脚本调用：关掉彩色和进度条，输出更好解析
    a << "--no-color" << "--no-progress";

    // ---- 难度 ----
    if (optBool(req.options, "difficulty")) {
        const int lv = optInt(req.options, "level", 7);
        a << "-d" << QStringLiteral("P%1").arg(qBound(1, lv, 20));
    }

    // ---- 走位策略 ----
    if (optBool(req.options, "path")) {
        const QString style = optStr(req.options, "pathMode");
        QString       mode  = "greedy";
        if (style.contains(QStringLiteral("几何"))) {
            mode = "polygon";
        } else if (style.contains(QStringLiteral("螺旋"))) {
            mode = "template";
        }
        a << "--path" << mode;
    }

    // ---- 节奏密度 ----
    if (optBool(req.options, "rhythm")) {
        a << "--rhythm";
    }

    // ---- 特殊砖：CLI 要求先给 --special 总开关 ----
    const bool wantTwirl = optBool(req.options, "twirl");
    const bool wantHold  = optBool(req.options, "hold");
    const bool wantSpeed = optBool(req.options, "speed");
    if (wantTwirl || wantHold || wantSpeed) {
        a << "--special";
        if (wantTwirl) {
            a << "--twirl";
        }
        if (wantHold) {
            a << "--hold";
        }
        if (wantSpeed) {
            a << "--speed";
        }
    }

    // ---- 特效 ----
    if (optBool(req.options, "aiEffects")) {
        a << "--effects";
    }

    // ---- AI 生成的特效事件文件 ----
    //  由 AiWorker 处理完后写入，cli 会把这些事件并入谱面
    if (!req.aiActionsFile.isEmpty()) {
        a << "--ai-actions" << req.aiActionsFile;
    }

    // ---- 谱面整理 ----
    //  界面上"自动整理谱面"勾了就显式传 --tidy。
    //  【注意】CLI 侧 tidy 已是**默认开启**（--no-tidy 才关），
    //  所以这里不勾也不会关闭它 —— 界面与命令行的默认行为保持一致。
    if (optBool(req.options, "tidy")) {
        a << "--tidy";
    }

    return a;
}

bool ChartRunner::running() const {
    return proc_ && proc_->state() != QProcess::NotRunning;
}

void ChartRunner::start(const RunRequest& req) {
    if (running()) {
        emit finished(false, -1, QStringLiteral("已有任务在运行"));
        return;
    }

    // ---- 前置检查：给出明确的中文错误，而不是让进程静默失败 ----
    if (!QFileInfo::exists(exePath_)) {
        emit finished(false, -1,
                      QStringLiteral("找不到 BeatWeaverCLI.exe：%1\n命令行版必须和界面放在同一目录。")
                          .arg(exePath_));
        return;
    }
    if (!QFileInfo::exists(req.inputPath)) {
        emit finished(false, -1,
                      QStringLiteral("找不到音频文件：%1").arg(req.inputPath));
        return;
    }
    // 输出目录自动创建
    const QFileInfo outInfo(req.outputPath);
    QDir().mkpath(outInfo.absolutePath());

    const QStringList args = buildArgs(req);
    outputPath_            = req.outputPath;

    emit outputLine(QStringLiteral("> %1 %2").arg(exePath_, args.join(' ')), false);

    if (!proc_) {
        proc_ = new QProcess(this);
        // 合并输出，按行切分后转发
        proc_->setProcessChannelMode(QProcess::MergedChannels);
        connect(proc_, &QProcess::readyRead, this, &ChartRunner::onReadyRead);
        connect(proc_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this](int code, QProcess::ExitStatus) { onProcessFinished(code); });
        connect(proc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                emit finished(false, -1, QStringLiteral("无法启动 BeatWeaverCLI.exe（权限或路径问题）"));
            }
        });
    }

    pending_.clear();
    proc_->start(exePath_, args);
    emit started();
}

void ChartRunner::cancel() {
    if (proc_ && proc_->state() != QProcess::NotRunning) {
        proc_->kill();
        proc_->waitForFinished(2000);
        emit outputLine(QStringLiteral("[已中止]"), true);
    }
}

void ChartRunner::onReadyRead() {
    if (!proc_) {
        return;
    }
    const QByteArray chunk = proc_->readAll();
    // BeatWeaverCLI.exe 输出的是 UTF-8（构建时带 /utf-8，控制台也设了 CP_UTF8）。
    // 早期用 fromLocal8Bit，在中文 Windows 上按 GBK 解码，
    // 结果整段日志乱码（用户截图确认："[5/5] 姝ｅ湪..."）。
    // 固定用 fromUtf8 解码。
    pending_ += QString::fromUtf8(chunk);

    // 按行切分；进度条用 \r 刷新，这里也当作分隔符
    int start = 0;
    for (int i = 0; i < pending_.size(); ++i) {
        const QChar c = pending_.at(i);
        if (c == QLatin1Char('\n') || c == QLatin1Char('\r')) {
            const QString line = pending_.mid(start, i - start).trimmed();
            if (!line.isEmpty()) {
                const bool isErr = line.contains(QStringLiteral("[error]")) ||
                                   line.contains(QStringLiteral("失败")) ||
                                   line.contains(QStringLiteral("错误"));
                emit outputLine(line, isErr);
            }
            start = i + 1;
        }
    }
    pending_ = pending_.mid(start);
}

void ChartRunner::onProcessFinished(int exitCode) {
    // 输出剩余内容
    if (!pending_.trimmed().isEmpty()) {
        emit outputLine(pending_.trimmed(), false);
        pending_.clear();
    }

    const bool ok = (exitCode == 0);
    QString    msg;
    if (ok) {
        msg = QStringLiteral("谱面已生成：%1").arg(outputPath_);
    } else {
        msg = QStringLiteral("生成失败（退出码 %1）").arg(exitCode);
    }
    emit finished(ok, exitCode, msg);
}

}  // namespace bw


