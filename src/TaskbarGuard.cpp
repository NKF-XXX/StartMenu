// Панель: вернуться на место, если её убрала чужая программа — свернула, спрятала, сдвинула или сняла «поверх всех»
#include "TaskbarWindow.h"

#include "PanelScreen.h"
#include "Shell.h"

#include <windows.h>

#include <QVariantAnimation>

void TaskbarWindow::guardSay(const QString& what)
{
    if (m_guardSaid >= 0 && m_clock.elapsed() - m_guardSaid < 60000) // кто-то убирает её снова и снова — журнал не забиваем
        return;
    m_guardSaid = m_clock.elapsed();
    WinShell::log(QStringLiteral("панель: %1 — возвращаю; впереди было %2").arg(what, WinShell::describeWindow(WinShell::foregroundWindow())));
}

void TaskbarWindow::guardFolded()
{
    const HWND h = reinterpret_cast<HWND>(internalWinId());
    if (!h || !isVisible())
        return;
    guardSay(QStringLiteral("её свернула другая программа"));
    if (IsIconic(h))
        ShowWindow(h, SW_SHOWNOACTIVATE);
    placeAppBar();
    m_glass.follow(h);
}

// Зовут раз в 100 мс; full — раз в 2 с
void TaskbarWindow::guardSelf(bool full)
{
    const HWND h = reinterpret_cast<HWND>(internalWinId());
    if (!h || m_preview || !isVisible())
        return;
    const auto say = [this](const QString& what) { guardSay(what); };
    if (IsIconic(h)) // обычно окно уже развернул WindowGuard, это страховка
        guardFolded();
    if (!full)
        return;
    if (!IsWindowVisible(h))
    {
        say(QStringLiteral("её спрятала другая программа"));
        ShowWindow(h, SW_SHOWNOACTIVATE);
        placeAppBar();
    }
    const bool rides = m_hide.anim && m_hide.anim->state() == QAbstractAnimation::Running;
    RECT r = {};
    if (!rides && !m_hide.home.isEmpty() && !(PanelScreen::second() && !m_monitor) && GetWindowRect(h, &r))
    {
        const int pad = qRound(m_fxPad * devicePixelRatioF());
        const QRect want(hiddenPos(m_hide.home.adjusted(0, -pad, 0, 0)), QSize(m_hide.home.width(), m_hide.home.height() + pad));
        const bool off = qAbs(r.left - want.x()) > 2 || qAbs(r.top - want.y()) > 2 || qAbs(r.right - r.left - want.width()) > 2
                         || qAbs(r.bottom - r.top - want.height()) > 2;
        m_guardOff = off ? m_guardOff + 1 : 0;
        if (m_guardOff == 2 || (m_guardOff > 2 && m_guardOff % 10 == 0)) // два раза подряд: в первый её мог двигать наш же пересчёт
        {
            say(QStringLiteral("стоит не на месте [%1,%2 %3×%4]").arg(r.left).arg(r.top).arg(r.right - r.left).arg(r.bottom - r.top));
            placeAppBar();
        }
    }
    if (!panelBelow() && !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST))
    {
        say(QStringLiteral("сняли «поверх всех окон»"));
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    m_glass.follow(h); // со стеклом под ней могли сделать то же самое
}
