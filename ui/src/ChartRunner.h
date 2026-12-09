// ============================================================================
//  ChartRunner.h  -  调用 bw.exe 生成谱面
//  ---------------------------------------------------------------------------
//  UI 版不是摆设：所有生成能力都来自命令行版 bw.exe，
//  这里负责把界面上勾选的选项翻译成命令行参数，再启动子进程执行。
//
//  关系：
//    BeatWeaver.exe（界面）  --参数-->  BeatWeaverCLI.exe（真正的生成器）
//  这样能力只有一份实现，界面不是另起炉灶，命令行也能单独用。
//
//  执行方式：QProcess 异步启动，实时读 stdout/stderr 显示在日志区，
//  用户可以随时中止。生成完成后自动打开输出目录。
// ============================================================================
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

class QProcess;

namespace bw {

// ---------------------------------------------------------------------------
//  一次生成请求
// ---------------------------------------------------------------------------
struct RunRequest {
    QString     inputPath;     // 音频文件
    QString     outputPath;    // 输出 zip
    QJsonObject options;       // 界面上的勾选项（来自 TaskRecord.options）

    // AI 生成的特效事件文件路径（可选）。
    //  流程：先不带它跑一次生成拿到砖数 -> AI 处理 -> 写事件文件
    //  -> 再带 --ai-actions 跑一次最终生成。
    QString aiActionsFile;
};

// ---------------------------------------------------------------------------
//  生成器
// ---------------------------------------------------------------------------
class ChartRunner : public QObject {
    Q_OBJECT

public:
    explicit ChartRunner(QObject* parent = nullptr);

    // bw.exe 的实际路径（默认取 exe 同目录下的 bw.exe）
    void setExecutable(const QString& path);
    QString executable() const { return exePath_; }

    // 把界面选项翻译成命令行参数（公开出来便于单元检查）
    static QStringList buildArgs(const RunRequest& req);

    bool running() const;
    void start(const RunRequest& req);
    void cancel();

signals:
    // 新增一行输出（stdout 或 stderr）
    void outputLine(const QString& line, bool isError);
    // 进程结束：exitCode 为 0 表示成功
    void finished(bool success, int exitCode, const QString& message);
    void started();

private:
    void onReadyRead();
    void onProcessFinished(int exitCode);

    QProcess* proc_ = nullptr;
    QString   exePath_;
    QString   pending_;
    QString   outputPath_;
};

}  // namespace bw


