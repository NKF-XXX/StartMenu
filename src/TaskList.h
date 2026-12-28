#pragma once
#include <QHash>
#include <QImage>
#include <QList>
#include <QString>
#include <functional>

// Что программы сообщают своей кнопке на панели задач (ITaskbarList3): прогресс и значок-бейдж.
// explorerframe.dll в каждой программе берёт у первого окна Shell_TrayWnd свойство "TaskbandHWND" и шлёт туда сообщения WM_USER + N.
// Наше Shell_TrayWnd уже держит TrayHost: ставим свойство на него, получатель — своё скрытое окно в том же потоке.
// Каждое сообщение пересылается родной ленте кнопок Проводника, поэтому миниатюры, вкладки и прочее работают как раньше.
// Свойства окон Проводника не меняем. Программа помнит окно-получатель и ищет его заново, только когда оно исчезло:
// уже открытые программы, успевшие запомнить окно Проводника, появятся здесь после своего перезапуска.
namespace TaskList
{
    enum Offset : quint32 // N в WM_USER + N; номера сверены с explorerframe.dll 10.0.26300 и ManagedShell
    {
        ProgressValue = 64,   // wParam — окно, lParam — 0…ProgressFull
        ProgressState = 65,   // lParam — TBPF_*
        ThumbAdd = 76,        // кнопки миниатюры: lParam — разделяемая память
        ThumbUpdate = 77,
        ThumbImages = 78,
        Overlay = 79,         // lParam — HICON, живёт до ответа на сообщение; 0 — снять
        ThumbTip = 80,
        ThumbClip = 81,
        OverlayText = 85      // описание бейджа: lParam — разделяемая память со строкой; 0 — нет
    };
    // Значение приходит уже пересчитанным: 0 или 1 + готово * 65532 / всего; готово всё — 65534
    constexpr quint32 ProgressFull = 0xFFFE;

    enum class Prog { None, Busy, Normal, Paused, Error }; // Busy — «идёт, но сколько осталось, неизвестно»

    struct Button
    {
        Prog prog = Prog::None;
        quint32 value = 0;
        QImage badge;
        quint64 badgeSerial = 0;  // растёт при каждой смене: ключ кеша и «какой бейдж новее»
        QString badgeText;
        bool empty() const { return prog == Prog::None && badge.isNull() && badgeText.isEmpty(); }
    };
    struct Progress
    {
        Prog prog = Prog::None;
        int pct = 0;
        bool operator==(const Progress& o) const { return prog == o.prog && pct == o.pct; }
    };

    int percent(quint32 value);
    void setValue(Button& b, quint32 value);  // значение без состояния само включает обычный прогресс, как в Windows
    void setState(Button& b, quint32 flags);
    Progress pick(const QList<Button>& group);    // группа окон: окно, которому осталось больше всех; Busy — если других нет
    int countOf(const QString& badgeText);        // «182 345 сообщений» → число; 0 — числа нет или их несколько
    Button badgeOf(const QList<Button>& group);   // самый новый бейдж группы
    bool sharedParam(quint32 offset);             // в lParam — разделяемая память (SHAllocShared), а не число

    // Поток TrayHost. native — родная лента кнопок Проводника (0 — нет), changed — что-то изменилось (зовётся из этого же потока)
    bool attach(quintptr trayWnd, std::function<quintptr()> native, std::function<void()> changed);
    void ensure();   // вернуть свойство, если его сняли, и забыть закрытые окна
    void detach();

    QHash<quintptr, Button> buttons(); // любой поток; ключ — окно программы
    quintptr key(quintptr hwnd);       // HWND из чужого процесса: значащие только 32 бита
    QString stats();

    QStringList selfTest(); // своё окно-получатель и поддельная «лента» под другим классом; живые панели не трогает
}
