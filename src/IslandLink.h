#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <functional>

class QTimer;

// Свои островки в меню: сценарий исполняет панель (один на оба места), меню показывает его вид и передаёт нажатия.
// Связь — WM_COPYDATA между двумя окнами-сообщениями. Панели нет — меню исполняет островки само, пока она не появится.
namespace IslandLink
{
    // Панель
    void serve(const std::function<void()>& wantedChanged); // повторно можно; wantedChanged — меню попросило другие островки
    QStringList wanted();                                   // какие островки нужны меню
    bool takeMenu(const QString& folder, const QJsonArray& items); // последним нажимали в меню — список показать там
    void touchedHere(const QString& folder);                // нажали на самой панели

    // Меню
    class Client : public QObject
    {
        Q_OBJECT
    public:
        static Client* get();
        void setWanted(const QStringList& folders);
        void setLive(bool on);                              // виджет на экране: присылать изменения
        void send(const QString& folder, const QString& event, const QJsonObject& extra = {});
        void click(const QString& folder);
        void choose(const QString& folder, const QJsonObject& item);
        void restart(const QString& folder);
        bool local() const { return m_local; }              // панели нет, исполняем сами

    signals:
        void changed();
        void menu(const QString& folder, const QJsonArray& items);

    private:
        friend void clientGot(const QJsonObject& o);
        friend QStringList selfTest();
        explicit Client(QObject* parent);
        void look();
        void state();
        void goLocal(bool on);
        void act(const QString& what, const QString& folder, const QJsonObject& arg);

        QStringList m_wanted;
        QTimer* m_look = nullptr;
        quintptr m_server = 0;
        int m_missing = 0;
        bool m_live = false, m_local = false, m_hooked = false;
    };

    QStringList selfTest(); // пусто — всё верно
}
