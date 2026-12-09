// ============================================================================
//  main.cpp  -  BeatWeaver Studio 入口
//  ---------------------------------------------------------------------------
//  一个独立的 Qt6 桌面程序，与命令行版 bw.exe 互不干扰。
//  职责：任务的创建与记录、模板的编辑与保存、主题切换。
//
//  --selftest  开发期自检：自动打开两个弹窗并退出（供截图验证界面）
// ============================================================================
#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QTimer>

#include "MainWindow.h"
#include "ThemeManager.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    app.setApplicationName("BeatWeaver Studio");
    app.setOrganizationName("BeatWeaver");
    app.setApplicationVersion("0.1.0");

    // 应用图标：来自 Qt 资源（ui/resources/resources.qrc）
    //  .ico 里含 16/32/48/64/128/256 六个尺寸，Windows 会自动按场景挑合适的那张
    QIcon appIcon(QStringLiteral(":/beatweaver.ico"));
    if (!appIcon.isNull()) {
        app.setWindowIcon(appIcon);
    }

    // 中文字体：优先微软雅黑，保证中文不发虚
    QFont f(QStringLiteral("Microsoft YaHei UI"));
    f.setPointSizeF(9.5);
    app.setFont(f);

    // 主题管理器必须在主窗口之前创建（先应用样式表）
    bw::ThemeManager theme(&app);

    bw::MainWindow win(&theme);
    win.show();

    // 开发期自检：用环境变量触发（WIN32 子系统程序拿不到可靠命令行参数）
    //   set BW_UI_SELFTEST=1 后启动，会自动打开两个弹窗并退出，便于截图检查布局
    if (!qEnvironmentVariableIsEmpty("BW_UI_SELFTEST")) {
        // 从环境变量读要打开哪个弹窗：newtask / templates / ai（默认 newtask）
        const QString which = qEnvironmentVariable("BW_UI_SELFTEST").trimmed().toLower();
        QTimer::singleShot(800, &win, [&win, which] {
            if (which == "templates") {
                win.debugOpenTemplates();
            } else if (which == "ai") {
                win.debugOpenAiSettings();
            } else if (which == "run") {
                win.debugRunFirstTask();
            } else {
                win.debugOpenNewTask();
            }
        });
        QTimer::singleShot(20000, &app, [] { qApp->quit(); });
    }

    return app.exec();
}


