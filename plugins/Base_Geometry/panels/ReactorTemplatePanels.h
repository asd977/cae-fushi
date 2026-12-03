#pragma once

#include <BasePage.h>
#include <CadTypes.h>
#include <QJsonObject>

namespace Ui
{
class SingleChannelDialog;
class ChannelArrayDialog;
class CoreThermalDomainDialog;
}

class SingleChannelDialog : public BasePage
{
    Q_OBJECT
public:
    explicit SingleChannelDialog(QWidget* parent = nullptr);
    ~SingleChannelDialog() override;
    void beforeLoad() override {}
    void beforeUnload() override {}
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& obj) override;
private slots:
    void onApplyClicked();
private:
    void updateStatus(const QString& text, bool ok);
    Ui::SingleChannelDialog* ui = nullptr;
};

class ChannelArrayDialog : public BasePage
{
    Q_OBJECT
public:
    explicit ChannelArrayDialog(QWidget* parent = nullptr);
    ~ChannelArrayDialog() override;
    void beforeLoad() override {}
    void beforeUnload() override {}
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& obj) override;
private slots:
    void onApplyClicked();
    void updateLatticeUi();
private:
    ChannelArrayParameters parameters() const;
    void updateStatus(const QString& text, bool ok);
    Ui::ChannelArrayDialog* ui = nullptr;
};

class CoreThermalDomainDialog : public BasePage
{
    Q_OBJECT
public:
    explicit CoreThermalDomainDialog(QWidget* parent = nullptr);
    ~CoreThermalDomainDialog() override;
    void beforeLoad() override {}
    void beforeUnload() override {}
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& obj) override;
private slots:
    void onApplyClicked();
    void updateLatticeUi();
private:
    CoreThermalDomainParameters parameters() const;
    void updateStatus(const QString& text, bool ok);
    Ui::CoreThermalDomainDialog* ui = nullptr;
};
