// ============================================================================
//  AiSettingsDialog.cpp  -  AI 设置实现
// ============================================================================
#include "AiSettingsDialog.h"

#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace bw {

AiSettingsDialog::AiSettingsDialog(AiKeyStore* store, QWidget* parent)
    : GlassDialog(parent), store_(store), client_(this) {
    setWindowTitle(QStringLiteral("AI 设置"));
    resize(600, 460);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 16);
    root->setSpacing(14);

    {
        auto* title = new QLabel(QStringLiteral("AI 设置"), this);
        title->setObjectName("title");
        root->addWidget(title);

        auto* sub = new QLabel(
            QStringLiteral("填一次就会记下来，下次自动填好。密钥会以圆点隐藏显示，不会被人看到。"),
            this);
        sub->setObjectName("subtitle");
        sub->setWordWrap(true);
        root->addWidget(sub);
    }

    // ---------------- 服务商 ----------------
    {
        auto* box  = new QGroupBox(QStringLiteral("用哪家的 AI"), this);
        auto* form = new QFormLayout(box);
        form->setSpacing(10);

        providerBox_ = new QComboBox(box);
        for (const AiProvider& p : aiProviders()) {
            providerBox_->addItem(p.name, p.id);
        }
        form->addRow(QStringLiteral("服务商"), providerBox_);

        // Key 行：输入框 + 显示/隐藏切换
        auto* keyRow = new QWidget(box);
        auto* keyLay = new QHBoxLayout(keyRow);
        keyLay->setContentsMargins(0, 0, 0, 0);
        keyLay->setSpacing(8);

        keyEdit_ = new QLineEdit(keyRow);
        keyEdit_->setEchoMode(QLineEdit::Password);   // 默认隐藏
        keyEdit_->setPlaceholderText(QStringLiteral("粘贴你的 API Key"));
        revealBtn_ = new QPushButton(QStringLiteral("显示"), keyRow);
        revealBtn_->setCheckable(true);
        revealBtn_->setFixedWidth(64);

        keyLay->addWidget(keyEdit_, 1);
        keyLay->addWidget(revealBtn_);
        form->addRow(QStringLiteral("API Key"), keyRow);

        modelEdit_ = new QLineEdit(box);
        modelEdit_->setPlaceholderText(QStringLiteral("留空用默认模型"));
        form->addRow(QStringLiteral("模型名"), modelEdit_);

        baseUrlEdit_ = new QLineEdit(box);
        baseUrlEdit_->setPlaceholderText(QStringLiteral("留空用默认地址"));
        form->addRow(QStringLiteral("接口地址"), baseUrlEdit_);

        baseUrlHint_ = new QLabel(box);
        baseUrlHint_->setObjectName("hint");
        baseUrlHint_->setWordWrap(true);
        form->addRow(QString(), baseUrlHint_);

        root->addWidget(box);
    }

    // ---------------- 状态 + 测试 ----------------
    {
        auto* box = new QGroupBox(QStringLiteral("检查一下能不能用"), this);
        auto* lay = new QVBoxLayout(box);
        lay->setSpacing(8);

        auto* row = new QHBoxLayout();
        auto* testBtn = new QPushButton(QStringLiteral("测试连接"), box);
        statusLabel_  = new QLabel(QStringLiteral("还没测试"), box);
        statusLabel_->setObjectName("hint");
        statusLabel_->setWordWrap(true);
        row->addWidget(testBtn);
        row->addWidget(statusLabel_, 1);
        lay->addLayout(row);

        connect(testBtn, &QPushButton::clicked, this, &AiSettingsDialog::onTestConnection);
        root->addWidget(box);
    }

    root->addStretch(1);

    // ---------------- 底部 ----------------
    {
        auto* row = new QHBoxLayout();
        row->addStretch(1);
        auto* cancel = new QPushButton(QStringLiteral("取消"), this);
        auto* save   = new QPushButton(QStringLiteral("保存"), this);
        save->setObjectName("primary");
        save->setDefault(true);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(save, &QPushButton::clicked, this, &AiSettingsDialog::onSave);
        row->addWidget(cancel);
        row->addWidget(save);
        root->addLayout(row);
    }

    connect(providerBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &AiSettingsDialog::onProviderChanged);
    connect(revealBtn_, &QPushButton::clicked, this, &AiSettingsDialog::onToggleReveal);

    // 初始化：选中上次用的服务商
    providerBox_->setCurrentIndex(0);
    loadProvider(providerBox_->currentData().toString());
}

void AiSettingsDialog::loadProvider(const QString& id) {
    // 自动带出该服务商上次保存的 Key（自动记忆）
    keyEdit_->setText(store_->keyFor(id));
    modelEdit_->setText(store_->modelFor(id));
    baseUrlEdit_->setText(store_->baseUrlFor(id));

    // 显示默认地址提示
    for (const AiProvider& p : aiProviders()) {
        if (p.id == id) {
            if (p.baseUrl.isEmpty()) {
                baseUrlHint_->setText(
                    QStringLiteral("自定义服务商需要自己填完整的 chat/completions 地址"));
            } else {
                baseUrlHint_->setText(QStringLiteral("默认地址：%1").arg(p.baseUrl));
            }
            if (modelEdit_->text().isEmpty() && !p.defaultModel.isEmpty()) {
                modelEdit_->setPlaceholderText(
                    QStringLiteral("留空用默认：%1").arg(p.defaultModel));
            }
            break;
        }
    }

    // Key 重新隐藏
    revealed_ = false;
    revealBtn_->setChecked(false);
    keyEdit_->setEchoMode(QLineEdit::Password);
    revealBtn_->setText(QStringLiteral("显示"));
    statusLabel_->setText(keyEdit_->text().isEmpty() ? QStringLiteral("还没有填 Key")
                                                     : QStringLiteral("已记住这个服务商的 Key"));
}

void AiSettingsDialog::onProviderChanged(int) {
    // 切换前先把当前填的内容存到上一个服务商名下
    persistCurrent();
    loadProvider(providerBox_->currentData().toString());
}

void AiSettingsDialog::persistCurrent() {
    const QString id = providerBox_->currentData().toString();
    if (id.isEmpty()) {
        return;
    }
    store_->setKey(id, keyEdit_->text().trimmed());
    store_->setModel(id, modelEdit_->text().trimmed());
    store_->setBaseUrl(id, baseUrlEdit_->text().trimmed());
}

void AiSettingsDialog::onToggleReveal() {
    revealed_ = revealBtn_->isChecked();
    keyEdit_->setEchoMode(revealed_ ? QLineEdit::Normal : QLineEdit::Password);
    revealBtn_->setText(revealed_ ? QStringLiteral("隐藏") : QStringLiteral("显示"));
}

void AiSettingsDialog::onTestConnection() {
    const QString key = keyEdit_->text().trimmed();
    if (key.isEmpty()) {
        statusLabel_->setText(QStringLiteral("请先填 API Key"));
        return;
    }

    statusLabel_->setText(QStringLiteral("正在连接…"));

    client_.setProvider(providerBox_->currentData().toString(), key,
                        modelEdit_->text().trimmed(), baseUrlEdit_->text().trimmed());

    AiRequest req;
    req.systemPrompt = QStringLiteral("你是一个测试助手。");
    req.userPrompt   = QStringLiteral("只回复两个字：可用");
    req.maxTokens    = 16;
    req.temperature  = 0.0;

    const AiResponse resp = client_.chatBlocking(req, 30000);
    if (resp.ok) {
        statusLabel_->setText(QStringLiteral("连接成功，模型可用"));
    } else {
        statusLabel_->setText(QStringLiteral("连接失败：") + resp.error);
    }
}

void AiSettingsDialog::onSave() {
    persistCurrent();
    accept();
}

QString AiSettingsDialog::providerId() const {
    return providerBox_->currentData().toString();
}

QString AiSettingsDialog::apiKey() const {
    return keyEdit_->text().trimmed();
}

QString AiSettingsDialog::model() const {
    return modelEdit_->text().trimmed();
}

QString AiSettingsDialog::baseUrl() const {
    return baseUrlEdit_->text().trimmed();
}

}  // namespace bw



