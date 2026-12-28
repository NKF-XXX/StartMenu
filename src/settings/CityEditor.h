#pragma once
#include <QStringList>
#include <QWidget>
#include <functional>
#include <memory>

#include "../Settings.h"

class HttpCancel;
class QCompleter;
class QLabel;
class QLineEdit;
class QStandardItemModel;
class QTimer;
class QVBoxLayout;

// Список городов — общий у виджета «Часы» и панели (Settings::clockZones): строки с названием и «Убрать», ниже поиск: сразу по встроенному списку, следом через интернет
class CityListEditor : public QWidget
{
public:
    std::function<void()> onEdited;

    CityListEditor();
    ~CityListEditor() override;
    void reload();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void refill();
    void searchOnline(); // любой город мира; сверх встроенного списка
    void setHint(const QString& state = QString());
    void add(const QString& entry);
    void edited();

    QStringList m_shown;
    bool m_built = false;
    QVBoxLayout* m_list = nullptr;
    QLineEdit* m_search = nullptr;
    QStandardItemModel* m_model = nullptr;
    QCompleter* m_completer = nullptr;
    QLabel* m_hint = nullptr;
    QTimer* m_delay = nullptr;            // запрос — когда перестали печатать
    std::shared_ptr<HttpCancel> m_http;  // отмена прошлого запроса
};
