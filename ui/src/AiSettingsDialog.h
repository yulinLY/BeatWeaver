// ============================================================================
//  AiSettingsDialog.h  -  AI 服务商与 API Key 设置
//  ---------------------------------------------------------------------------
//  · 支持多个服务商（OpenAI / DeepSeek / 智谱 / 通义 / 月之暗面 / 自定义）
//  · API Key 自动记忆：切换服务商会自动带出该服务商上次填的 Key
//  · API Key 自动隐藏：输入框始终以圆点显示，不暴露明文
//  · 提供"测试连接"按钮，当场验证 Key 是否可用
// ============================================================================
#pragma once

#include "GlassDialog.h"

#include "AiClient.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace bw {

class AiSettingsDialog : public GlassDialog {
    Q_OBJECT

public:
    explicit AiSettingsDialog(AiKeyStore* store, QWidget* parent = nullptr);

    // 当前选中的服务商与凭据（供主窗口构建 AiClient 用）
    QString providerId() const;
    QString apiKey() const;
    QString model() const;
    QString baseUrl() const;

private slots:
    void onProviderChanged(int index);
    void onToggleReveal();
    void onTestConnection();
    void onSave();

private:
    void loadProvider(const QString& id);
    void persistCurrent();

    AiKeyStore* store_ = nullptr;

    QComboBox* providerBox_ = nullptr;
    QLineEdit* keyEdit_     = nullptr;
    QLineEdit* modelEdit_   = nullptr;
    QLineEdit* baseUrlEdit_ = nullptr;
    QLabel*    baseUrlHint_ = nullptr;
    QLabel*    statusLabel_ = nullptr;
    QPushButton* revealBtn_ = nullptr;

    AiClient client_;
    bool     revealed_ = false;
};

}  // namespace bw




