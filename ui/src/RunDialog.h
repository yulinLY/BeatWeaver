// ============================================================================
//  RunDialog.h  -  执行生成时的进度窗口（含 AI 阶段）
//  ---------------------------------------------------------------------------
//  两阶段流程：
//    1) 先用 bw.exe 生成一版谱面 —— 拿到真实砖数、BPM 等摘要
//    2) 若勾了 AI 任务，把摘要交给 AI，多轮处理后得到特效事件
//    3) 再带 --ai-actions 跑一次最终生成，把 AI 事件并入谱面
//  每轮 AI 的请求与回复摘要都会打到日志区，用户能看见 AI 在做什么。
// ============================================================================
#pragma once

#include "GlassDialog.h"

#include "AiWorker.h"
#include "ChartRunner.h"

class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

namespace bw {

class RunDialog : public GlassDialog {
    Q_OBJECT

public:
    explicit RunDialog(const RunRequest& req, QWidget* parent = nullptr);

    // AI 设置（由主窗口注入）
    void setAiSettings(const AiRunSettings& s);

    bool succeeded() const { return succeeded_; }

protected:
    void closeEvent(QCloseEvent* e) override;

private slots:
    void onLine(const QString& line, bool isError);
    void onFinished(bool ok, int exitCode, const QString& msg);
    void onCancel();

private:
    QString renderSteps(int cur) const;   // 渲染步骤指示器
    void startStage0();       // AI 参数推荐
    void startStage1();       // 生成初版
    void startAiStage();      // AI 处理（当前已停用）
    void startAiStageUnused();   // 旧实现，保留参考
    void startStage2();       // 带 AI 事件重新生成
    void appendLog(const QString& line, bool isError = false);

    // 从初版 zip 里读出摘要（BPM、砖数）
    ChartSummary readSummaryFromZip(const QString& zipPath);

    RunRequest    req_;
    AiRunSettings aiSettings_;
    ChartSummary  summary_;
    QString       aiEventsFile_;

    ChartRunner runner_;
    AiWorker*   aiWorker_ = nullptr;

    bool succeeded_ = false;
    bool running_   = false;
    int  stage_     = 0;   // 1 = 初版生成, 2 = AI, 3 = 最终生成

    QLabel*         status_    = nullptr;
    QLabel*         stepLabel_ = nullptr;   // 步骤指示器（第 0~3 步）
    QPlainTextEdit* log_       = nullptr;
    QProgressBar*   bar_       = nullptr;
    QPushButton*    cancelBtn_ = nullptr;
    QPushButton*    openBtn_   = nullptr;
    QPushButton*    closeBtn_  = nullptr;
};

}  // namespace bw






