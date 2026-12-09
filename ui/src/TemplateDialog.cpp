// ============================================================================
//  TemplateDialog.cpp  -  模板管理弹窗实现
// ============================================================================
#include "TemplateDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>

namespace bw {

TemplateDialog::TemplateDialog(TaskStore* store, QWidget* parent)
    : GlassDialog(parent), store_(store) {
    setWindowTitle(QStringLiteral("模板管理"));
    resize(940, 760);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(14);

    {
        auto* title = new QLabel(QStringLiteral("模板管理"), this);
        title->setObjectName("title");
        root->addWidget(title);

        auto* sub = new QLabel(
            QStringLiteral("模板就是一套存好的设置。做好以后可以在「新建任务」里点「导入」直接套用。"
                           "这里同样只是记录，不会生成谱面。"),
            this);
        sub->setObjectName("subtitle");
        sub->setWordWrap(true);
        root->addWidget(sub);
    }

    // ---------------- 左侧列表 + 右侧表单 ----------------
    auto* split = new QSplitter(Qt::Horizontal, this);

    // 左：模板列表
    {
        auto* left  = new QWidget(split);
        auto* lv    = new QVBoxLayout(left);
        lv->setContentsMargins(0, 0, 0, 0);
        lv->setSpacing(8);

        auto* lbl = new QLabel(QStringLiteral("已有模板"), left);
        lv->addWidget(lbl);

        list_ = new QListWidget(left);
        lv->addWidget(list_, 1);

        auto* row = new QHBoxLayout();
        auto* addBtn = new QPushButton(QStringLiteral("新建"), left);
        auto* delBtn = new QPushButton(QStringLiteral("删除"), left);
        row->addWidget(addBtn);
        row->addWidget(delBtn);
        row->addStretch(1);
        lv->addLayout(row);

        connect(addBtn, &QPushButton::clicked, this, &TemplateDialog::onNewTemplate);
        connect(delBtn, &QPushButton::clicked, this, &TemplateDialog::onDeleteTemplate);
        connect(list_, &QListWidget::currentRowChanged, this, &TemplateDialog::onSelectTemplate);

        split->addWidget(left);
    }

    // 右：编辑区
    {
        auto* right = new QWidget(split);
        auto* rv    = new QVBoxLayout(right);
        rv->setContentsMargins(12, 0, 0, 0);
        rv->setSpacing(10);

        auto* box  = new QGroupBox(QStringLiteral("模板内容"), right);
        auto* form = new QFormLayout(box);
        form->setSpacing(10);

        nameEdit_ = new QLineEdit(box);
        nameEdit_->setPlaceholderText(QStringLiteral("给模板起个名字，比如「抒情慢歌」"));
        form->addRow(QStringLiteral("模板名字"), nameEdit_);

        descEdit_ = new QLineEdit(box);
        descEdit_->setPlaceholderText(QStringLiteral("一句话说明这个模板适合什么，比如「砖不密，好读」"));
        form->addRow(QStringLiteral("简单说明"), descEdit_);

        rv->addWidget(box);

        auto* scroll = new QScrollArea(right);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);

        formHost_ = new QWidget(scroll);
        auto* fl  = new QVBoxLayout(formHost_);
        fl->setContentsMargins(0, 0, 8, 0);
        fl->setSpacing(10);

        buildOptionGroups(formHost_, fl);
        fl->addStretch(1);

        scroll->setWidget(formHost_);
        rv->addWidget(scroll, 1);

        auto* saveRow = new QHBoxLayout();
        saveRow->addStretch(1);
        auto* saveBtn = new QPushButton(QStringLiteral("保存模板"), right);
        saveBtn->setObjectName("primary");
        connect(saveBtn, &QPushButton::clicked, this, &TemplateDialog::onSaveTemplate);
        saveRow->addWidget(saveBtn);
        rv->addLayout(saveRow);

        split->addWidget(right);
    }

    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 3);
    root->addWidget(split, 1);

    // ---------------- 底部关闭 ----------------
    {
        auto* row = new QHBoxLayout();
        auto* hint = new QLabel(
            QStringLiteral("提示：模板保存后不会自动生成谱面，只是把设置记下来。"), this);
        hint->setObjectName("hint");
        row->addWidget(hint, 1);

        auto* close = new QPushButton(QStringLiteral("关闭"), this);
        connect(close, &QPushButton::clicked, this, &QDialog::accept);
        row->addWidget(close);
        root->addLayout(row);
    }

    refreshList();
    updateParamVisibility();
}

void TemplateDialog::buildOptionGroups(QWidget* container, QVBoxLayout* layout) {
    for (const OptionDef& def : optionDefinitions()) {
        auto* box = new QGroupBox(container);
        auto* lay = new QVBoxLayout(box);
        lay->setSpacing(8);

        GroupWidgets g;
        g.key   = def.key;
        g.check = new QCheckBox(def.label, box);

        auto* hint = new QLabel(def.hint, box);
        hint->setObjectName("hint");
        hint->setWordWrap(true);
        hint->setContentsMargins(24, 0, 0, 0);

        g.params = new QWidget(box);
        auto* pl = new QFormLayout(g.params);
        pl->setContentsMargins(24, 6, 0, 4);
        pl->setSpacing(8);

        for (const SubOption& s : def.subs) {
            if (s.kind == SubOption::Combo) {
                auto* cb = new QComboBox(g.params);
                cb->addItems(s.choices);
                const int idx = cb->findText(s.defaultValue);
                if (idx >= 0) {
                    cb->setCurrentIndex(idx);
                }
                pl->addRow(new QLabel(s.label, g.params), cb);
                paramWidgets_[s.key] = cb;
            } else if (s.kind == SubOption::Spin) {
                auto* sb = new QSpinBox(g.params);
                sb->setRange(1, 20);
                sb->setValue(s.defaultValue.toInt() > 0 ? s.defaultValue.toInt() : 7);
                pl->addRow(new QLabel(s.label, g.params), sb);
                paramWidgets_[s.key] = sb;
            } else if (s.kind == SubOption::Text) {
                auto* te = new QPlainTextEdit(g.params);
                te->setPlaceholderText(s.hint);
                te->setMinimumHeight(70);
                te->setMaximumHeight(110);
                te->setPlainText(s.defaultValue);
                pl->addRow(new QLabel(s.label, g.params), te);
                paramWidgets_[s.key] = te;
            }
        }
        g.params->setVisible(false);

        lay->addWidget(g.check);
        lay->addWidget(hint);
        lay->addWidget(g.params);

        groups_.append(g);
        checkByKey_[def.key] = g.check;

        connect(g.check, &QCheckBox::toggled, this, &TemplateDialog::updateParamVisibility);
        layout->addWidget(box);
    }
}

void TemplateDialog::updateParamVisibility() {
    for (GroupWidgets& g : groups_) {
        if (g.params) {
            g.params->setVisible(g.check->isChecked());
        }
    }
}

void TemplateDialog::refreshList() {
    const QString keep = currentName_;
    list_->clear();
    for (const TemplateRecord& t : store_->templates()) {
        auto* item = new QListWidgetItem(t.name, list_);
        item->setToolTip(t.description);
    }
    // 恢复选中
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->text() == keep) {
            list_->setCurrentRow(i);
            return;
        }
    }
    if (list_->count() > 0 && currentName_.isEmpty()) {
        list_->setCurrentRow(0);
    }
}

void TemplateDialog::onSelectTemplate() {
    const int row = list_->currentRow();
    if (row < 0) {
        return;
    }
    const QList<TemplateRecord> all = store_->templates();
    if (row >= all.size()) {
        return;
    }
    currentName_ = all[row].name;
    loadTemplateIntoForm(all[row]);
}

void TemplateDialog::loadTemplateIntoForm(const TemplateRecord& t) {
    nameEdit_->setText(t.name);
    descEdit_->setText(t.description);

    for (auto it = checkByKey_.cbegin(); it != checkByKey_.cend(); ++it) {
        it.value()->setChecked(false);
    }

    const QJsonObject& o = t.options;
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
        const QString    key = it.key();
        const QJsonValue v   = it.value();

        if (checkByKey_.contains(key)) {
            checkByKey_[key]->setChecked(v.isBool() ? v.toBool() : true);
            continue;
        }
        if (paramWidgets_.contains(key)) {
            QWidget* w = paramWidgets_[key];
            if (auto* cb = qobject_cast<QComboBox*>(w)) {
                const QString s   = v.isString() ? v.toString() : QString::number(v.toInt());
                const int     idx = cb->findText(s);
                if (idx >= 0) {
                    cb->setCurrentIndex(idx);
                } else if (v.isDouble()) {
                    const int n = v.toInt();
                    if (n >= 0 && n < cb->count()) {
                        cb->setCurrentIndex(n);
                    }
                }
            } else if (auto* sb = qobject_cast<QSpinBox*>(w)) {
                sb->setValue(v.toInt(sb->value()));
            } else if (auto* te = qobject_cast<QPlainTextEdit*>(w)) {
                te->setPlainText(v.toString());
            }
        }
    }
    updateParamVisibility();
}

QJsonObject TemplateDialog::collectOptions() const {
    QJsonObject o;
    for (auto it = checkByKey_.cbegin(); it != checkByKey_.cend(); ++it) {
        o[it.key()] = it.value()->isChecked();
    }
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

void TemplateDialog::onNewTemplate() {
    currentName_.clear();
    nameEdit_->clear();
    descEdit_->clear();
    for (auto it = checkByKey_.cbegin(); it != checkByKey_.cend(); ++it) {
        it.value()->setChecked(false);
    }
    updateParamVisibility();
    nameEdit_->setFocus();
    list_->clearSelection();
}

void TemplateDialog::onSaveTemplate() {
    const QString name = nameEdit_->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("还差一步"),
                             QStringLiteral("请先给模板起个名字。"));
        return;
    }

    TemplateRecord t;
    t.name        = name;
    t.description = descEdit_->text().trimmed();
    t.options     = collectOptions();
    t.createdAt   = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");

    store_->addTemplate(t);
    currentName_ = name;
    changed_     = true;
    refreshList();

    QMessageBox::information(this, QStringLiteral("已保存"),
                             QStringLiteral("模板「%1」已经保存，可以在新建任务时导入。").arg(name));
}

void TemplateDialog::onDeleteTemplate() {
    const int row = list_->currentRow();
    if (row < 0) {
        return;
    }
    const QList<TemplateRecord> all = store_->templates();
    if (row >= all.size()) {
        return;
    }
    const QString name = all[row].name;
    if (QMessageBox::question(this, QStringLiteral("确认删除"),
                              QStringLiteral("确定要删除模板「%1」吗？").arg(name)) !=
        QMessageBox::Yes) {
        return;
    }
    store_->removeTemplate(name);
    changed_ = true;
    currentName_.clear();
    refreshList();
    onNewTemplate();
}

}  // namespace bw




