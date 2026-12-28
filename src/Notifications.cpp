#include "Notifications.h"

#include <QCoreApplication>
#include <QPointer>
#include <chrono>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>

namespace
{
    using winrt::Windows::UI::Notifications::Management::UserNotificationListener;
    using winrt::Windows::UI::Notifications::Management::UserNotificationListenerAccessStatus;

    struct ComScope
    {
        bool ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        ~ComScope()
        {
            if (ok)
                CoUninitialize();
        }
    };

    Notifications::Access from(UserNotificationListenerAccessStatus s)
    {
        switch (s)
        {
        case UserNotificationListenerAccessStatus::Allowed: return Notifications::Access::Allowed;
        case UserNotificationListenerAccessStatus::Denied: return Notifications::Access::Denied;
        default: return Notifications::Access::Unspecified;
        }
    }
}

Notifications::Access Notifications::access()
{
    ComScope com;
    try
    {
        return from(UserNotificationListener::Current().GetAccessStatus());
    }
    catch (const winrt::hresult_error&)
    {
        return Access::Unknown;
    }
}

int Notifications::count()
{
    ComScope com;
    try
    {
        const UserNotificationListener l = UserNotificationListener::Current();
        if (l.GetAccessStatus() != UserNotificationListenerAccessStatus::Allowed)
            return -1;
        const auto op = l.GetNotificationsAsync(winrt::Windows::UI::Notifications::NotificationKinds::Toast);
        if (op.wait_for(std::chrono::seconds(5)) != winrt::Windows::Foundation::AsyncStatus::Completed)
        {
            op.Cancel();
            return -1;
        }
        return static_cast<int>(op.GetResults().Size());
    }
    catch (const winrt::hresult_error&)
    {
        return -1;
    }
}

void Notifications::request(QObject* ctx, std::function<void(Access)> done)
{
    QPointer<QObject> guard(ctx);
    const auto answer = [guard, done = std::move(done)](Access a) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, done, a] {
            if (guard)
                done(a);
        }, Qt::QueuedConnection);
    };
    try
    {
        UserNotificationListener::Current().RequestAccessAsync().Completed([answer](const auto& op, winrt::Windows::Foundation::AsyncStatus st) {
            answer(st == winrt::Windows::Foundation::AsyncStatus::Completed ? from(op.GetResults()) : Access::Unknown);
        });
    }
    catch (const winrt::hresult_error&)
    {
        answer(Access::Unknown);
    }
}

void Notifications::openCenter()
{
    INPUT in[4] = {};
    for (INPUT& i : in)
        i.type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[3].ki.wVk = VK_LWIN;
    in[1].ki.wVk = in[2].ki.wVk = 'N';
    in[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
    SendInput(4, in, sizeof(INPUT));
}
