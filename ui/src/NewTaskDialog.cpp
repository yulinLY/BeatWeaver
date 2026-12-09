// ============================================================================
//  NewTaskDialog.cpp  -  新建任务弹窗实现
// ============================================================================
#include "NewTaskDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

namespace bw {

NewTaskDialog::NewTaskDialog(const QList<TemplateRecord>& templates, QWidget* parent)
    : GlassDialog(parent), templates_(templates) {
    setWindowTitle(QStringLiteral("新建任务"));
    resize(720, 820);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(14);

    // ---------------- 标题 ----------------
    {
        auto* title = new QLabel(QStringLiteral("新建任务"), this);
        title->setObjectName("title");
        root->addWidget(title);

        auto* sub = new QLabel(
            QStringLiteral("勾上你想做的，勾上以后下面会展开可以调的地方。"
                           "保存后在主界面选中这条任务、点「开始生成」就能出谱面。"),
            this);
        sub->setObjectName("subtitle");
        sub->setWordWrap(true);
        root->addWidget(sub);
    }

    // ---------------- 音频与任务名 ----------------
    {
        auto* box  = new QGroupBox(QStringLiteral("用哪首歌"), this);
        auto* form = new QFormLayout(box);
        form->setSpacing(10);

        auto* audioRow = new QWidget(box);
        auto* audioLay = new QHBoxLayout(audioRow);
        audioLay->setContentsMargins(0, 0, 0, 0);
        audioLay->setSpacing(8);
        audioEdit_ = new QLineEdit(audioRow);
        audioEdit_->setPlaceholderText(QStringLiteral("选择音乐文件（mp3 / wav / flac）"));
        auto* browse = new QPushButton(QStringLiteral("浏览…"), audioRow);
        audioLay->addWidget(audioEdit_, 1);
        audioLay->addWidget(browse);
        connect(browse, &QPushButton::clicked, this, [this] {
            const QString f = QFileDialog::getOpenFileName(
                this, QStringLiteral("选择音乐文件"), QString(),
                QStringLiteral("音频文件 (*.mp3 *.wav *.flac *.ogg *.m4a)"));
            if (!f.isEmpty()) {
                audioEdit_->setText(f);
            }
        });
        form->addRow(QStringLiteral("音乐文件"), audioRow);

        nameEdit_ = new QLineEdit(box);
        nameEdit_->setPlaceholderText(QStringLiteral("留空就自动起名"));
        form->addRow(QStringLiteral("任务名字"), nameEdit_);

        root->addWidget(box);
    }

    // ---------------- 导入模板 ----------------
    {
        auto* box = new QGroupBox(QStringLiteral("导入模板（可选）"), this);
        auto* lay = new QHBoxLayout(box);
        lay->setSpacing(8);

        templateBox_ = new QComboBox(box);
        templateBox_->addItem(QStringLiteral("（不使用模板）"));
        for (const TemplateRecord& t : templates_) {
            templateBox_->addItem(t.name);
        }
        templateHint_ = new QLabel(box);
        templateHint_->setObjectName("hint");
        templateHint_->setWordWrap(true);

        auto* importBtn = new QPushButton(QStringLiteral("导入"), box);
        connect(importBtn, &QPushButton::clicked, this, &NewTaskDialog::onImportTemplate);

        lay->addWidget(templateBox_, 1);
        lay->addWidget(importBtn);
        lay->addWidget(templateHint_, 2);

        root->addWidget(box);
    }

    // ---------------- 选项区（可滚动） ----------------
    {
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);

        optionContainer_ = new QWidget(scroll);
        optionLayout_    = new QVBoxLayout(optionContainer_);
        optionLayout_->setContentsMargins(0, 0, 8, 0);
        optionLayout_->setSpacing(10);

        for (const OptionDef& d : optionDefinitions()) {
            buildOptionGroup(d);
        }
        optionLayout_->addStretch(1);

        scroll->setWidget(optionContainer_);
        root->addWidget(scroll, 1);
    }

    // ---------------- 顺便存成模板 ----------------
    {
        auto* box = new QGroupBox(QStringLiteral("顺便存成模板（可选）"), this);
        auto* lay = new QVBoxLayout(box);
        lay->setSpacing(8);

        saveAsTemplate_ = new QCheckBox(QStringLiteral("把这套设置存成模板，下次直接用"), box);
        lay->addWidget(saveAsTemplate_);

        auto* row = new QWidget(box);
        auto* rl  = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(8);
        newTplName_ = new QLineEdit(row);
        newTplName_->setPlaceholderText(QStringLiteral("模板名字"));
        newTplDesc_ = new QLineEdit(row);
        newTplDesc_->setPlaceholderText(QStringLiteral("一句话说明（可选）"));
        rl->addWidget(newTplName_, 1);
        rl->addWidget(newTplDesc_, 2);
        lay->addWidget(row);

        // 未勾选时禁用这两行
        row->setEnabled(false);
        connect(saveAsTemplate_, &QCheckBox::toggled, row, &QWidget::setEnabled);

        root->addWidget(box);
    }

    // ---------------- 底部按钮 ----------------
    {
        auto* row = new QHBoxLayout();
        summaryLabel_ = new QLabel(this);
        summaryLabel_->setObjectName("hint");
        row->addWidget(summaryLabel_, 1);

        auto* cancel = new QPushButton(QStringLiteral("取消"), this);
        auto* ok     = new QPushButton(QStringLiteral("保存任务"), this);
        ok->setObjectName("primary");
        ok->setDefault(true);

        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(ok, &QPushButton::clicked, this, [this] {
            if (audioEdit_->text().trimmed().isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("还差一步"),
                                     QStringLiteral("请先选择音乐文件。"));
                return;
            }
            if (saveAsTemplate_->isChecked() && newTplName_->text().trimmed().isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("还差一步"),
                                     QStringLiteral("勾了「存成模板」，请填一个模板名字。"));
                return;
            }
            accept();
        });

        row->addWidget(cancel);
        row->addWidget(ok);
        root->addLayout(row);
    }

    updateParamVisibility();
}

// ---------------------------------------------------------------------------
//  构建一个选项组：勾选框 + 可展开的参数区
// ---------------------------------------------------------------------------
void NewTaskDialog::buildOptionGroup(const OptionDef& def) {
    auto* box  = new QGroupBox(optionContainer_);
    auto* lay  = new QVBoxLayout(box);
    lay->setSpacing(8);

    GroupWidgets g;
    g.check = new QCheckBox(def.label, box);
    g.check->setChecked(false);

    auto* hint = new QLabel(def.hint, box);
    hint->setObjectName("hint");
    hint->setWordWrap(true);
    hint->setContentsMargins(24, 0, 0, 0);

    // 参数区：默认隐藏，勾选后展开
    g.params = new QWidget(box);
    auto* pl = new QFormLayout(g.params);
    pl->setContentsMargins(24, 6, 0, 4);
    pl->setSpacing(8);

    for (const SubOption& s : def.subs) {
        if (s.kind == SubOption::Combo) {
            auto* cb = new QComboBox(g.params);
            cb->addItems(s.choices);
            if (!s.defaultValue.isEmpty()) {
                const int idx = cb->findText(s.defaultValue);
                if (idx >= 0) {
                    cb->setCurrentIndex(idx);
                }
            }
            if (!s.hint.isEmpty()) {
                cb->setToolTip(s.hint);
            }
            auto* lbl = new QLabel(s.label, g.params);
            if (!s.hint.isEmpty()) {
                lbl->setToolTip(s.hint);
            }
            pl->addRow(lbl, cb);
            paramWidgets_[s.key] = cb;
        } else if (s.kind == SubOption::Spin) {
            auto* sb = new QSpinBox(g.params);
            sb->setRange(1, 20);
            sb->setValue(s.defaultValue.toInt() > 0 ? s.defaultValue.toInt() : 7);
            if (!s.hint.isEmpty()) {
                sb->setToolTip(s.hint);
            }
            auto* lbl = new QLabel(s.label, g.params);
            if (!s.hint.isEmpty()) {
                lbl->setToolTip(s.hint);
            }
            pl->addRow(lbl, sb);
            paramWidgets_[s.key] = sb;
        } else if (s.kind == SubOption::Text) {
            // 多行文本框：用于"给 AI 的额外要求"这类自由填写
            auto* te = new QPlainTextEdit(g.params);
            te->setPlaceholderText(s.hint);
            te->setMinimumHeight(74);
            te->setMaximumHeight(120);
            te->setPlainText(s.defaultValue);
            auto* lbl = new QLabel(s.label, g.params);
            pl->addRow(lbl, te);
            paramWidgets_[s.key] = te;
        }
    }
    g.params->setVisible(false);

    lay->addWidget(g.check);
    lay->addWidget(hint);
    lay->addWidget(g.params);

    groups_.append(g);
    checkByKey_[def.key] = g.check;

    connect(g.check, &QCheckBox::toggled, this, &NewTaskDialog::updateParamVisibility);

    optionLayout_->addWidget(box);
}

// ---------------------------------------------------------------------------
//  勾选状态变化：展开/收起参数区
// ---------------------------------------------------------------------------
void NewTaskDialog::updateParamVisibility() {
    for (GroupWidgets& g : groups_) {
        if (g.params) {
            g.params->setVisible(g.check->isChecked());
        }
    }
    // 更新底部摘要
    int n = 0;
    for (auto it = checkByKey_.cbegin(); it != checkByKey_.cend(); ++it) {
        if (it.value()->isChecked()) {
            ++n;
        }
    }
    if (summaryLabel_) {
        summaryLabel_->setText(n == 0 ? QStringLiteral("还没勾选任何项目（全部使用默认设置）")
                                      : QStringLiteral("已勾选 %1 项").arg(n));
    }
}

// ---------------------------------------------------------------------------
//  导入模板
// ---------------------------------------------------------------------------
void NewTaskDialog::onImportTemplate() {
    const int idx = templateBox_->currentIndex();
    if (idx <= 0 || idx - 1 >= templates_.size()) {
        if (templateHint_) {
            templateHint_->setText(QStringLiteral("请先在下拉框里选一个模板"));
        }
        return;
    }
    applyTemplate(templates_[idx - 1]);
}

void NewTaskDialog::applyTemplate(const TemplateRecord& t) {
    // 先全部清空，避免上一个模板的残留
    for (auto it = checkByKey_.cbegin(); it != checkByKey_.cend(); ++it) {
        it.value()->setChecked(false);
    }

    const QJsonObject& o = t.options;
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
        const QString key = it.key();
        const QJsonValue v = it.value();

        // 勾选类：值为 true 才勾上
        if (checkByKey_.contains(key)) {
            if (v.isBool()) {
                checkByKey_[key]->setChecked(v.toBool());
            } else {
                checkByKey_[key]->setChecked(true);
            }
            continue;
        }

        // 参数类：套到对应控件
        if (paramWidgets_.contains(key)) {
            QWidget* w = paramWidgets_[key];
            if (auto* cb = qobject_cast<QComboBox*>(w)) {
                const QString s = v.isString() ? v.toString() : QString::number(v.toInt());
                const int idx = cb->findText(s);
                if (idx >= 0) {
                    cb->setCurrentIndex(idx);
                } else {
                    // 存的是数值（如 "polygon"），尝试按序号映射
                    if (v.isDouble()) {
                        const int n = v.toInt();
                        if (n >= 0 && n < cb->count()) {
                            cb->setCurrentIndex(n);
                        }
                    }
                }
            } else if (auto* sb = qobject_cast<QSpinBox*>(w)) {
                sb->setValue(v.toInt(sb->value()));
            } else if (auto* te = qobject_cast<QPlainTextEdit*>(w)) {
                te->setPlainText(v.toString());
            }
        }
    }

    // 参数区的显隐由勾选状态决定
    updateParamVisibility();

    if (templateHint_) {
        templateHint_->setText(
            QStringLiteral("已套用「%1」：%2").arg(t.name, t.description));
    }
    if (nameEdit_->text().trimmed().isEmpty()) {
        nameEdit_->setText(t.name + QStringLiteral(" 任务"));
    }
}

// ---------------------------------------------------------------------------
//  读取当前所有值
// ---------------------------------------------------------------------------
QJsonObject NewTaskDialog::collectOptions() const {
    QJsonObject o;

    // 勾选状态
    for (auto it = checkByKey_.cbegin(); it != checkByKey_.cend(); ++it) {
        o[it.key()] = it.value()->isChecked();
    }

    // 参数值（只有勾选时才记录，避免存无用项）
    for (const OptionDef& d : optionDefinitions()) {
        const bool on = checkByKey_.contains(d.key) && checkByKey_[d.key]->isChecked();
        if (!on) {
            continue;
        }
        for (const SubOption& s : d.subs) {
            auto* w = paramWidgets_.value(s.key, nullptr);
            if (!w) {
                continue;
            }
            if (auto* cb = qobject_cast<QComboBox*>(w)) {
                o[s.key] = cb->currentText();
            } else if (auto* sb = qobject_cast<QSpinBox*>(w)) {
                o[s.key] = sb->value();
            } else if (auto* te = qobject_cast<QPlainTextEdit*>(w)) {
                o[s.key] = te->toPlainText();
            }
        }
    }
    return o;
}

TaskRecord NewTaskDialog::result() const {
    TaskRecord t;
    t.id         = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
    t.audioPath  = audioEdit_->text().trimmed();
    t.name       = nameEdit_->text().trimmed();
    if (t.name.isEmpty()) {
        const int slash = t.audioPath.lastIndexOf('/');
        QString base    = (slash >= 0) ? t.audioPath.mid(slash + 1) : t.audioPath;
        const int dot   = base.lastIndexOf('.');
        if (dot > 0) {
            base = base.left(dot);
        }
        t.name = base;
    }

    // ---- 自动追加区分后缀 -------------------------------------------------
    //
    //  问题：只用文件名当任务名时，同一首歌建两次任务就会重名
    //  （实测界面里出现两条一模一样的"纯音乐 任务"，根本分不清）。
    //  这里在用户没手动命名时，自动补上"难度 + 走位"作为区分。
    //  用户自己填了名字就完全尊重，不追加。
    if (nameEdit_->text().trimmed().isEmpty()) {
        QStringList tags;

        // 难度
        auto* sb = qobject_cast<QSpinBox*>(
            paramWidgets_.value(QStringLiteral("level"), nullptr));
        if (sb && checkByKey_.value(QStringLiteral("difficulty"), nullptr) &&
            checkByKey_[QStringLiteral("difficulty")]->isChecked()) {
            tags << QStringLiteral("P%1").arg(sb->value());
        }
        // 走位风格
        auto* pathCb = qobject_cast<QComboBox*>(
            paramWidgets_.value(QStringLiteral("pathMode"), nullptr));
        if (pathCb && checkByKey_.value(QStringLiteral("path"), nullptr) &&
            checkByKey_[QStringLiteral("path")]->isChecked()) {
            const QString style = pathCb->currentText();
            if (style.contains(QStringLiteral("几何"))) {
                tags << QStringLiteral("多边形");
            } else if (style.contains(QStringLiteral("螺旋"))) {
                tags << QStringLiteral("螺旋");
            } else {
                tags << QStringLiteral("直走");
            }
        }
        // 节奏密度
        if (checkByKey_.value(QStringLiteral("rhythm"), nullptr) &&
            checkByKey_[QStringLiteral("rhythm")]->isChecked()) {
            tags << QStringLiteral("跟节奏");
        }
        if (!tags.isEmpty()) {
            t.name += QStringLiteral(" · ") + tags.join(QStringLiteral("/"));
        }
    }
    const int tplIdx = templateBox_->currentIndex();
    if (tplIdx > 0 && tplIdx - 1 < templates_.size()) {
        t.templateName = templates_[tplIdx - 1].name;
    }
    t.options   = collectOptions();
    t.createdAt = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    t.enabled   = true;
    return t;
}

bool NewTaskDialog::wantsTemplate() const {
    return saveAsTemplate_ && saveAsTemplate_->isChecked();
}

QString NewTaskDialog::newTemplateName() const {
    return newTplName_ ? newTplName_->text().trimmed() : QString();
}

QString NewTaskDialog::newTemplateDesc() const {
    return newTplDesc_ ? newTplDesc_->text().trimmed() : QString();
}

}  // namespace bw




