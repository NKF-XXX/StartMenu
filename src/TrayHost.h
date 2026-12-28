#pragma once
#include <QImage>
#include <QList>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QUuid>

// Свой приёмник Shell_NotifyIcon, как у RetroBar/ManagedShell (TrayService): скрытое окно класса Shell_TrayWnd поверх
// родного по z-порядку. Shell_NotifyIcon в приложениях ищет окно через FindWindow("Shell_TrayWnd") и шлёт ему WM_COPYDATA —
// письмо приходит к нам. Всё полученное пересылаем родной панели Explorer (она остаётся в курсе, при сбое ничего не теряется).
// Внедрения в explorer.exe нет. Окно живёт в отдельном потоке со своим циклом сообщений: занятость GUI-потока не тормозит
// ни Explorer, ни приложения.
struct TrayHostIcon
{
    quintptr hwnd = 0;      // окно приложения, которому шлём uCallbackMessage
    quint32 uid = 0;
    quint32 callback = 0;   // uCallbackMessage; 0 — приложение сообщений не просило
    quint32 version = 0;    // NOTIFYICON_VERSION: 0, 3 или 4
    QUuid guid;             // NIF_GUID; пустой — значок опознаётся по hwnd + uid
    QString tip;
    QImage icon;
    quint64 iconSerial = 0; // растёт при каждой смене значка (ключ кеша QPixmap)
    bool hidden = false;    // NIS_HIDDEN: приложение само спрятало значок
    quint32 pid = 0;
    QString exe;            // полный путь exe процесса окна; может быть пуст (чужие права)
};

class TrayHostNotifier : public QObject
{
    Q_OBJECT
signals:
    void changed(); // список значков изменился (приходит в GUI-поток, частые изменения склеены)
    void tasksChanged(); // прогресс или бейдж программы изменился (TaskList::buttons), тоже склеено
};

namespace TrayHost
{
    enum class Button
    {
        Left,
        Right
    };

    bool start();              // идемпотентно; false — окно не создалось (причина в журнале)
    void stop();               // окно уничтожается, поток завершается; Explorer уже знает все значки
    bool running();
    bool ready();              // прошла ~1 с после старта: приложения успели перерегистрировать значки
    QList<TrayHostIcon> icons();
    QStringList leftExes(); // программы, которые убрали свой значок сами и ещё закрываются (полные пути)
    TrayHostNotifier* notifier();

    // Нажатие как у Explorer: AllowSetForegroundWindow + SendNotifyMessage(uCallbackMessage) в формате версии значка.
    // iconRect — место значка на нашей панели в физических пикселях (для Shell_NotifyIconGetRect); пустой — вся панель.
    bool click(quintptr hwnd, quint32 uid, Button b, bool dbl, const QRect& iconRect);
    // Повторить клич TaskbarCreated (приложения заново регистрируют значки у нас): в окна верхнего уровня и в окна-сообщения.
    // Не чаще раза в 10 с: false — рано или приёмник не работает. Результат придёт через notifier()->changed().
    bool rebroadcast();
    bool rebroadcastAllowed();
    void setHostRect(const QRect& physical); // где наша панель: туда же ставим своё Shell_TrayWnd (его ищут через GetWindowRect)

    quintptr explorerTrayWnd(); // родная Shell_TrayWnd (Explorer) — наше окно пропускается
    QStringList memorySelfTest(); // память значков между запусками панели; пусто — всё верно
    QStringList stats();        // счётчики для --trayhost-list
}
