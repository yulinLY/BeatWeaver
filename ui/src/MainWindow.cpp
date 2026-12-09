// ============================================================================
//  MainWindow.cpp  -  主窗口实现
// ============================================================================
#include "MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTableWidget>
#include <QVBoxLayout>

#include <QMoveEvent>
#include <QPainter>
#include <QTimer>
#include <QFileDialog>

#include "AiSettingsDialog.h"
#include "AiWorker.h"
#include "ChartRunner.h"
#include "RunDialog.h"
#include "BlurWindow.h"
#include "NewTaskDialog.h"
#include "TemplateDialog.h"
#include "ThemeManager.h"

namespace bw {

MainWindow::MainWindow(ThemeManager* theme, QWidget* parent)
    : QMainWindow(parent), theme_(theme) {
    setWindowTitle(QStringLiteral("BeatWeaver Studio"));
    resize(1080, 720);

    auto* central = new QWidget(this);
    auto* root    = new QVBoxLayout(central);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(14);

    // ---------------- 顶部：标题 + 主题切换 ----------------
    {
        auto* row = new QHBoxLayout();

        auto* titleBox = new QVBoxLayout();
        auto* title    = new QLabel(QStringLiteral("BeatWeaver Studio"), central);
        title->setObjectName("title");
        auto* sub = new QLabel(QStringLiteral("冰与火之舞谱面生成器 · 设置面板"), central);
        sub->setObjectName("subtitle");
        titleBox->addWidget(title);
        titleBox->addWidget(sub);
        row->addLayout(titleBox, 1);   // 左侧标题占满剩余空间

        // 主题
        auto* themeLabel = new QLabel(QStringLiteral("外观"), central);
        themeBox_        = new QComboBox(central);
        themeBox_->addItem(QStringLiteral("浅色"));
        themeBox_->addItem(QStringLiteral("深色"));
        themeBox_->addItem(QStringLiteral("跟随系统"));
        themeBox_->addItem(QStringLiteral("跟随时间"));   // 括号里的说明挪到 tooltip
        themeBox_->setToolTip(QStringLiteral("跟随时间：早上 6 点前用浅色，6 点后用深色"));
        themeBox_->setMinimumWidth(120);
        themeBox_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        // 初始化到当前模式
        themeBox_->setCurrentIndex(static_cast<int>(theme_->mode()));

        themeState_ = new QLabel(central);
        themeState_->setObjectName("hint");
        themeState_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);

        row->addWidget(themeLabel);
        row->addWidget(themeBox_);
        row->addSpacing(8);
        row->addWidget(themeState_);

        connect(themeBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                &MainWindow::onThemeModeChanged);

        root->addLayout(row);
    }

    // ---------------- 主按钮 ----------------
    {
        auto* row = new QHBoxLayout();
        row->setSpacing(10);

        auto* newTaskBtn = new QPushButton(QStringLiteral("新建任务"), central);
        newTaskBtn->setObjectName("primary");
        newTaskBtn->setMinimumHeight(42);
        newTaskBtn->setMinimumWidth(160);
        connect(newTaskBtn, &QPushButton::clicked, this, &MainWindow::onNewTask);

        auto* tplBtn = new QPushButton(QStringLiteral("编辑模板"), central);
        tplBtn->setObjectName("plainBtn");
        tplBtn->setMinimumHeight(42);
        tplBtn->setMinimumWidth(160);
        connect(tplBtn, &QPushButton::clicked, this, &MainWindow::onEditTemplates);

        auto* delBtn = new QPushButton(QStringLiteral("删除选中任务"), central);
        delBtn->setMinimumHeight(42);
        connect(delBtn, &QPushButton::clicked, this, &MainWindow::onDeleteTask);

        // 生成入口：UI 版不是只记设置，选中任务后点这里真正跑 bw.exe
        auto* runBtn = new QPushButton(QStringLiteral("开始生成"), central);
        runBtn->setMinimumHeight(42);
        runBtn->setMinimumWidth(140);
        connect(runBtn, &QPushButton::clicked, this, &MainWindow::onRunTask);

        auto* aiBtn = new QPushButton(QStringLiteral("AI 设置"), central);
        aiBtn->setMinimumHeight(42);
        aiBtn->setMinimumWidth(110);
        connect(aiBtn, &QPushButton::clicked, this, &MainWindow::onAiSettings);

        row->addWidget(newTaskBtn);
        row->addWidget(tplBtn);
        row->addWidget(runBtn);
        row->addWidget(delBtn);
        row->addWidget(aiBtn);
        row->addStretch(1);

        // AI 状态提示（是否已配好 Key）
        aiState_ = new QLabel(central);
        aiState_->setObjectName("hint");
        row->addWidget(aiState_);

        root->addLayout(row);
    }

    // ---------------- 任务列表 ----------------
    {
        auto* lbl = new QLabel(QStringLiteral("已记录的任务"), central);
        root->addWidget(lbl);

        taskTable_ = new QTableWidget(central);
        taskTable_->setColumnCount(4);        taskTable_->setHorizontalHeaderLabels(
            {QStringLiteral("任务名"), QStringLiteral("音乐文件"), QStringLiteral("用了模板"),
             QStringLiteral("创建时间")});
        // 半透明窗口下 QTableWidget 的表头/视口会渲染成黑块，
        // 显式设为不自动填背景 + 透明刷子，让 QSS 的半透明背景生效。
        // 半透明窗口下 QTableWidget 的表头会渲染成一条黑带
        // （Fusion 风格给 QHeaderView 铺了黑底，而 QSS 的 section 背景
        //  在 WA_TranslucentBackground 下不生效）。
        // 解决：表头单独设样式表（优先级高于全局 QSS），并关掉自动填背景。
        taskTable_->setAutoFillBackground(false);
        taskTable_->viewport()->setAutoFillBackground(false);
        taskTable_->horizontalHeader()->setAutoFillBackground(false);
        // 表头样式在构造时算一次，主题切换时还要重算——见 refreshHeaderStyle()
        refreshHeaderStyle();
        taskTable_->horizontalHeader()->setStretchLastSection(true);
        taskTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        taskTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        taskTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        taskTable_->verticalHeader()->setVisible(false);
        taskTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        taskTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        taskTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        taskTable_->setAlternatingRowColors(true);

        root->addWidget(taskTable_, 1);

        // 空状态：直接盖在表格上居中显示，比放在表格下方更醒目
        emptyHint_ = new QLabel(
            QStringLiteral("还没有任何任务\n\n点上方「新建任务」，选择音乐、勾选想要的选项，\n"
                           "保存后在这里选中它，再点「开始生成」"),
            central);
        emptyHint_->setObjectName("emptyState");
        emptyHint_->setAlignment(Qt::AlignCenter);
        emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        emptyHint_->setParent(taskTable_->viewport());
        emptyHint_->resize(taskTable_->viewport()->size());
        emptyHint_->show();
    }

    // ---------------- 底部说明 ----------------
    // 底部不再放说明文字：
    //   1) 表格用 stretch=1，说明文字会被挤到窗口外（实测只剩半行）
    //   2) 状态栏已经显示数据路径，再堆一行说明显得冗长
    //   3) 空状态提示已经交代了完整流程
    // 相关信息放进窗口 tooltip 和状态栏，不占布局高度。
    setToolTip(QStringLiteral("选中任务后点「开始生成」，界面会调用同目录的 bw.exe "
                              "完成分析、排砖和打包，产物是可直接拖进游戏的 zip"));
    setWindowTitle(QStringLiteral("BeatWeaver Studio - 冰与火之舞谱面生成器"));

    setCentralWidget(central);

    // =====================================================================
    //  实时毛玻璃（系统亚克力，铺满含标题栏）
    //  ---------------------------------------------------------------------
    //  做法参考 D:\libs\workdesk-qt\src\glass.cpp，要点：
    //    · 窗口像素必须带 alpha，DWM 才有地方透出系统材质
    //    · 这两个属性必须在第一次 show() 之前设好，
    //      show 之后再改会让 Qt 重建原生窗口，材质就失效了
    //
    //  【WA_NoSystemBackground 与表头黑带】
    //    workdesk-qt 里两个属性都设了，但它自己的界面全是自绘控件。
    //    本工程用了 QTableWidget，它的 QHeaderView 是独立的子窗口，
    //    在 WA_NoSystemBackground 下不参与 Qt 的背景擦除，会渲染成一条黑带。
    //    因此这里只设 WA_TranslucentBackground，背景擦除交给 paintEvent
    //    里的 CompositionMode_Source 刷透明来处理（效果等价，且不影响子窗口）。
    // =====================================================================
    setAttribute(Qt::WA_TranslucentBackground, true);

    central->setAttribute(Qt::WA_TranslucentBackground, true);
    central->setAutoFillBackground(false);

    // 主题切换：重新设置材质（明暗会改变亚克力的染色）并整窗重绘
    connect(theme_, &ThemeManager::styleChanged, this, [this](ThemeStyle s) {
        QTimer::singleShot(0, this, [this, s] { BlurWindow::apply(this, s == ThemeStyle::Dark); });
        refreshHeaderStyle();
    });

    // 状态栏：数据文件位置
    statusBar()->showMessage(QStringLiteral("设置保存在：") + store_.dataDir());

    // 材质必须在窗口有了原生句柄之后才能挂，延后到事件循环首帧
    QTimer::singleShot(0, this, [this] {
        BlurWindow::apply(this, theme_->style() == ThemeStyle::Dark);
        update();
    });

    // 主题变化时刷新状态文字
    connect(theme_, &ThemeManager::styleChanged, this, [this](ThemeStyle) {
        themeState_->setText(QStringLiteral("当前：") +
                             ThemeManager::styleDisplayName(theme_->style()));
    });
    themeState_->setText(QStringLiteral("当前：") + ThemeManager::styleDisplayName(theme_->style()));

    refreshTasks();
}

// ---------------------------------------------------------------------------
//  毛玻璃
// ---------------------------------------------------------------------------
//  表头样式：跟随当前主题重算
//  ---------------------------------------------------------------------------
//  为什么单独设而不是走全局 QSS：Fusion 风格会给 QHeaderView 铺一层黑底，
//  而 WA_TranslucentBackground 下全局 QSS 的 section 背景不生效，
//  结果就是表头一条黑带。直接给控件设样式表优先级更高，能压住。
//  但它的颜色是写死的字符串，主题切换时必须重算，否则深色模式下
//  表头还停在浅蓝（用户反馈"深色没生效"就是这个原因）。
// ---------------------------------------------------------------------------
void MainWindow::refreshHeaderStyle() {
    if (!taskTable_) {
        return;
    }
    const bool dark = (theme_->style() == ThemeStyle::Dark);
    taskTable_->horizontalHeader()->setStyleSheet(
        QStringLiteral("QHeaderView { background: transparent; border: none; }"
                       "QHeaderView::section { background: %1; color: %2;"
                       "  border: none; border-bottom: 1px solid %3;"
                       "  padding: 8px; font-weight: 600; }")
            .arg(dark ? QStringLiteral("rgba(38, 72, 126, 0.85)")
                      : QStringLiteral("rgba(206, 225, 250, 0.95)"),
                 dark ? QStringLiteral("#9cc2f5") : QStringLiteral("#1e4b8f"),
                 dark ? QStringLiteral("rgba(74, 122, 196, 0.5)")
                      : QStringLiteral("rgba(147,178,226,0.8)")));
}

// ---------------------------------------------------------------------------
//  绘制
//  ---------------------------------------------------------------------------
//  窗口像素带 alpha（WA_TranslucentBackground），DWM 的亚克力材质在底层。
//  这里的关键是顺序（参考 workdesk-qt 的实现）：
//    1) CompositionMode_Source 把脏区刷成**完全透明**
//       —— 少了这步，新一帧会盖在旧像素上，拖动/展开时会拖出残影
//    2) 叠一层很淡的主题遮罩，让文字在任何壁纸上都读得清
//    3) 顶部加一道反光、底部压一点暗，玻璃才有"厚度"
//  注意不能填实色，否则材质被盖住 —— 上一版就是因为画了一层不透明渐变。
// ---------------------------------------------------------------------------
void MainWindow::paintEvent(QPaintEvent* e) {
    QPainter p(this);
    const QRect r = e->rect();

    // 1) 刷透明
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(r, Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);

    // 2) 主题遮罩（带蓝色调）
    //
    //  原先是中性黑 QColor(18,21,26)，叠加亚克力透出的壁纸（常偏暖色）
    //  后中性相消，整窗变成棕灰 —— 用户看到的"蓝色控件"周围是一片脏灰。
    //  现在改成带蓝的深靛色，把背景强行拉成蓝色基调：
    //    深色：#0d1a2e
    //    亮色：#eef4fd
    //  同时提高不透明度，进一步压住壁纸本身的杂色。
    const bool dark = (theme_->style() == ThemeStyle::Dark);
    p.fillRect(r, dark ? QColor(13, 26, 46, 200) : QColor(238, 244, 253, 190));

    // 3) 玻璃光泽
    QLinearGradient gloss(0, 0, 0, height());
    gloss.setColorAt(0.0, QColor(255, 255, 255, dark ? 26 : 44));
    gloss.setColorAt(0.42, QColor(255, 255, 255, 0));
    gloss.setColorAt(1.0, QColor(0, 0, 0, dark ? 20 : 8));
    p.fillRect(r, gloss);

    // 子控件（按钮、表格等）由它们自己画半透明面板
    QMainWindow::paintEvent(e);
}

// ---------------------------------------------------------------------------
void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
}

void MainWindow::onThemeModeChanged(int index) {
    theme_->setMode(static_cast<ThemeMode>(index));
    themeState_->setText(QStringLiteral("当前：") + ThemeManager::styleDisplayName(theme_->style()));
}

// ---------------------------------------------------------------------------
void MainWindow::refreshTasks() {
    const QList<TaskRecord> list = store_.tasks();
    taskTable_->setRowCount(list.size());

    for (int i = 0; i < list.size(); ++i) {
        const TaskRecord& t = list[i];
        // 任务名：如果重名，自动补上"模板/难度"作为区分
        //
        //  旧任务是用文件名命名的，同一首歌建两次就重名
        //  （实测出现两条完全一样的"纯音乐 任务"）。
        //  这里在显示层补后缀，不改动存储，老数据也能立刻区分开。
        QString displayName = t.name;
        int     dupCount    = 0;
        for (const TaskRecord& other : list) {
            if (&other != &t && other.name == t.name) {
                ++dupCount;
            }
        }
        if (dupCount > 0) {
            QStringList tag;
            if (!t.templateName.isEmpty()) {
                tag << t.templateName;
            }
            const int lv = t.options.value("level").toInt(0);
            if (lv > 0) {
                tag << QStringLiteral("P%1").arg(lv);
            }
            if (!tag.isEmpty()) {
                displayName += QStringLiteral("  ·  ") + tag.join(QStringLiteral(" / "));
            } else {
                // 没有任何可区分的字段时，用创建时间后几位
                displayName += QStringLiteral("  ·  ") + t.createdAt.right(5);
            }
        }
        taskTable_->setItem(i, 0, new QTableWidgetItem(displayName));
        taskTable_->setItem(i, 1, new QTableWidgetItem(QFileInfo(t.audioPath).fileName()));
        taskTable_->setItem(i, 2,
                            new QTableWidgetItem(t.templateName.isEmpty() ? QStringLiteral("—")
                                                                          : t.templateName));
        taskTable_->setItem(i, 3, new QTableWidgetItem(t.createdAt));

        // 完整路径放 tooltip
        taskTable_->item(i, 1)->setToolTip(t.audioPath);

        // 把 id 存在第一列
        taskTable_->item(i, 0)->setData(Qt::UserRole, t.id);
    }

    // 空状态提示盖在表格视口上，跟随其尺寸变化
    if (emptyHint_) {
        emptyHint_->setGeometry(taskTable_->viewport()->rect());
        emptyHint_->setVisible(list.isEmpty());
        if (!list.isEmpty()) {
            emptyHint_->lower();
        } else {
            emptyHint_->raise();
        }
    }
}

// ---------------------------------------------------------------------------
void MainWindow::onNewTask() {
    NewTaskDialog dlg(store_.templates(), this);
    dlg.setTheme(theme_);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const TaskRecord t = dlg.result();
    store_.addTask(t);

    // 顺便存成模板
    if (dlg.wantsTemplate()) {
        TemplateRecord tr;
        tr.name        = dlg.newTemplateName();
        tr.description = dlg.newTemplateDesc();
        tr.options     = t.options;
        tr.createdAt   = t.createdAt;
        store_.addTemplate(tr);
    }

    refreshTasks();
    statusBar()->showMessage(QStringLiteral("已记录任务「%1」（未执行）").arg(t.name), 4000);
}

// ---------------------------------------------------------------------------
//  开发期自检：非模态打开，便于截图
// ---------------------------------------------------------------------------
void MainWindow::debugOpenNewTask() {
    auto* dlg = new NewTaskDialog(store_.templates(), this);
    dlg->setTheme(theme_);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(false);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

void MainWindow::debugOpenTemplates() {
    // 先彻底关掉新建任务弹窗（含延迟销毁，避免叠影）
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w)) {
            d->hide();
            d->close();
            d->deleteLater();
        }
    }
    QApplication::processEvents();   // 立即处理销毁，避免截到过渡帧

    auto* dlg = new TemplateDialog(&store_, this);
    dlg->setTheme(theme_);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(false);
    dlg->resize(980, 780);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

// ---------------------------------------------------------------------------
//  开始生成：把选中的任务交给 bw.exe 真正执行
//  ---------------------------------------------------------------------------
void MainWindow::onRunTask() {
    const int row = taskTable_->currentRow();
    if (row < 0) {
        QMessageBox::information(
            this, QStringLiteral("提示"),
            QStringLiteral("请先在列表里选中一个任务。\n\n"
                           "还没有任务的话，点「新建任务」把设置记下来。"));
        return;
    }
    QTableWidgetItem* item = taskTable_->item(row, 0);
    if (!item) {
        return;
    }
    const QString id   = item->data(Qt::UserRole).toString();
    const QString name = item->text();

    // 从 store 里取完整记录（表格只显示了摘要）
    TaskRecord task;
    bool       found = false;
    for (const TaskRecord& t : store_.tasks()) {
        if (t.id == id) {
            task  = t;
            found = true;
            break;
        }
    }
    if (!found) {
        QMessageBox::warning(this, QStringLiteral("出错了"),
                             QStringLiteral("找不到这条任务的完整记录。"));
        return;
    }

    // ---- 输出路径：默认放在任务同目录，用户可改 ----
    const QFileInfo inInfo(task.audioPath);
    QString         defOut = inInfo.absolutePath() + "/" + inInfo.completeBaseName() + ".zip";

    const QString outPath = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存到哪里"), defOut, QStringLiteral("谱面包 (*.zip)"));
    if (outPath.isEmpty()) {
        return;
    }

    RunRequest req;
    req.inputPath  = task.audioPath;
    req.outputPath = outPath.endsWith(".zip", Qt::CaseInsensitive) ? outPath : outPath + ".zip";
    req.options    = task.options;

    // 检查 bw.exe 是否存在，缺了给出明确提示
    ChartRunner probe(this);
    if (!QFileInfo::exists(probe.executable())) {
        QMessageBox::critical(
            this, QStringLiteral("缺少命令行程序"),
            QStringLiteral("找不到 bw.exe：\n%1\n\n"
                           "界面只是外壳，真正的生成由命令行版完成。\n"
                           "请确认 BeatWeaverCLI.exe 与 BeatWeaver.exe 在同一目录。")
                .arg(probe.executable()));
        return;
    }

    RunDialog dlg(req, this);
    dlg.setTheme(theme_);

    // 注入 AI 设置：勾选项 + API 凭据
    {
        AiRunSettings aiSet;
        const QJsonObject& o = task.options;
        aiSet.enableEffects    = o.value("aiEffects").toBool(false);
        aiSet.enableTidy       = o.value("aiTidy").toBool(false);
        aiSet.enableOptimize   = o.value("aiOptimize").toBool(false);
        aiSet.intensity        = effectIntensityFromKey(o.value("aiEffectIntensity").toString());
        aiSet.effectRounds     = qBound(1, o.value("aiEffectRounds").toInt(2), 8);
        aiSet.tidyRounds       = qBound(1, o.value("aiTidyRounds").toInt(2), 8);
        aiSet.optimizeRounds   = qBound(1, o.value("aiOptimizeRounds").toInt(2), 8);
        aiSet.extraRequirement = o.value("aiExtraText").toString();

        // 凭据：用当前已配置的服务商（都没配就留空，RunDialog 会明确提示）
        for (const AiProvider& p : aiProviders()) {
            const QString k = aiKeys_.keyFor(p.id);
            if (!k.isEmpty()) {
                aiSet.providerId = p.id;
                aiSet.apiKey     = k;
                aiSet.model      = aiKeys_.modelFor(p.id);
                aiSet.baseUrl    = aiKeys_.baseUrlFor(p.id);
                break;
            }
        }
        dlg.setAiSettings(aiSet);
    }

    dlg.exec();

    if (dlg.succeeded()) {
        statusBar()->showMessage(QStringLiteral("已生成：%1").arg(name), 5000);
    }
}

// ---------------------------------------------------------------------------
//  自检：不依赖鼠标，直接跑第一条任务（开发期验证日志与编码用）
// ---------------------------------------------------------------------------
void MainWindow::debugRunFirstTask() {
    if (store_.tasks().isEmpty()) {
        return;
    }
    const TaskRecord& t = store_.tasks().first();

    RunRequest req;
    req.inputPath  = t.audioPath;
    req.outputPath = "D:/BeatWeaver/output/_selftest_run.zip";
    req.options    = t.options;

    auto* dlg = new RunDialog(req, this);
    dlg->setTheme(theme_);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(false);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

// ---------------------------------------------------------------------------
void MainWindow::onAiSettings() {
    AiSettingsDialog dlg(&aiKeys_, this);
    dlg.setTheme(theme_);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    // 立即保存（对话框内部已 persist，这里兜一次底）
    aiKeys_.setKey(dlg.providerId(), dlg.apiKey());
    aiKeys_.setModel(dlg.providerId(), dlg.model());
    aiKeys_.setBaseUrl(dlg.providerId(), dlg.baseUrl());

    const bool ready = !dlg.apiKey().isEmpty();
    aiState_->setText(ready ? QStringLiteral("AI：已配置")
                            : QStringLiteral("AI：未配置"));
    statusBar()->showMessage(QStringLiteral("AI 设置已保存"), 3000);
}

// ---------------------------------------------------------------------------
void MainWindow::debugOpenAiSettings() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w)) {
            d->hide();
            d->close();
            d->deleteLater();
        }
    }
    QApplication::processEvents();

    auto* dlg = new AiSettingsDialog(&aiKeys_, this);
    dlg->setTheme(theme_);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setModal(false);
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}

// ---------------------------------------------------------------------------
void MainWindow::onEditTemplates() {
    TemplateDialog dlg(&store_, this);
    dlg.setTheme(theme_);
    dlg.exec();
    if (dlg.changed()) {
        statusBar()->showMessage(QStringLiteral("模板已更新"), 3000);
    }
}

// ---------------------------------------------------------------------------
void MainWindow::onDeleteTask() {
    const int row = taskTable_->currentRow();
    if (row < 0) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先在列表里选中一个任务。"));
        return;
    }
    QTableWidgetItem* item = taskTable_->item(row, 0);
    if (!item) {
        return;
    }
    const QString id   = item->data(Qt::UserRole).toString();
    const QString name = item->text();

    if (QMessageBox::question(this, QStringLiteral("确认删除"),
                              QStringLiteral("确定删除任务「%1」吗？").arg(name)) !=
        QMessageBox::Yes) {
        return;
    }

    store_.removeTask(id);
    refreshTasks();
    statusBar()->showMessage(QStringLiteral("已删除任务「%1」").arg(name), 3000);
}

}  // namespace bw























