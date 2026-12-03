#pragma once

#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;

namespace Corrosion
{

class CorrosionMaterialStore;

class MaterialLibraryDockWidget : public QWidget
{
    Q_OBJECT
public:
    explicit MaterialLibraryDockWidget(CorrosionMaterialStore* store, QWidget* parent = nullptr);

    void refreshLibrary();
    void focusSearch();

signals:
    void catalogMetalSelected(const QString& catalogId);
    void catalogMetalAddRequested(const QString& catalogId);
    void projectMetalSelected(const QString& projectId);
    void catalogElectrolyteSelected(const QString& catalogId);
    void newCustomMetalRequested();
    void newElectrolyteRequested();
    void newThinFilmRequested();

private slots:
    void rebuildFilteredList();
    void onListItemClicked();
    void onListItemDoubleClicked();

private:
    CorrosionMaterialStore* m_store = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QComboBox* m_categoryCombo = nullptr;
    QListWidget* m_listWidget = nullptr;
    QLabel* m_sourceLabel = nullptr;
};

} // namespace Corrosion
