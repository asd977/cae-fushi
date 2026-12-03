#pragma once

#include <BasePage.h>

#include <QDoubleSpinBox>
#include <QJsonObject>
#include <QLabel>
#include <QSpinBox>

namespace Ui
{
class FuelBundleDialog;
}

class FuelBundleDialog : public BasePage
{
    Q_OBJECT

public:
    explicit FuelBundleDialog(QWidget* parent = nullptr);
    ~FuelBundleDialog() override;

    void beforeLoad() override {}
    void beforeUnload() override {}
    QJsonObject saveJson() override;
    void loadJson(const QJsonObject& obj) override;

private slots:
    void onApplyClicked();

private:
    void updateStatus(const QString& text, bool ok);

private:
    Ui::FuelBundleDialog* ui = nullptr;
};
