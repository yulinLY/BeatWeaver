// ============================================================================
//  MainWindow.h  -  主窗口
//  ---------------------------------------------------------------------------
//  两个主入口：新建任务 / 编辑模板。
//  外加主题切换（浅色 / 深色 / 跟随系统 / 跟随时间）。
// ============================================================================
#pragma once

#include <QMainWindow>
#include <QList>

#include "AiClient.h"
#include "BlurWindow.h"
#include "TaskModel.h"

class QComboBox;
class QLabel;
class QTableWidget;

namespace bw {

class ThemeManager;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(ThemeManager* theme, QWidget* parent = nullptr);

    // 开发期自检用：以非模态方式打开弹窗，便于截图查看布局
    void debugOpenNewTask();
    void debugOpenTemplates();
    void debugOpenAiSettings();
    void debugRunFirstTask();   // 自检：直接跑第一条任务

protected:
    void resizeEvent(QResizeEvent* e) override;
    void paintEvent(QPaintEvent* e) override;

private slots:
    void onNewTask();
    void onEditTemplates();
    void onDeleteTask();
    void onRunTask();
    void onAiSettings();
    void onThemeModeChanged(int index);
    void refreshTasks();

private:
    // 按当前主题重算表头样式（全局 QSS 在透明窗口下压不住 QHeaderView）
    void refreshHeaderStyle();
    ThemeManager* theme_ = nullptr;

    QComboBox*    themeBox_ = nullptr;
    QLabel*       themeState_ = nullptr;
    QLabel*       aiState_ = nullptr;
    QTableWidget* taskTable_ = nullptr;
    QLabel*       emptyHint_ = nullptr;

    TaskStore store_;
    AiKeyStore aiKeys_;
};

}  // namespace bw





