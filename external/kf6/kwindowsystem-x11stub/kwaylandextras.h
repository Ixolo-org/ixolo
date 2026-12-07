/*
    MINIX no-op stand-in for KWindowSystem's KWaylandExtras.

    KWaylandExtras is the wayland-backend half of KWindowSystem
    (KWINDOWSYSTEM_WAYLAND); our KWindowSystem builds neither platform backend
    (the wayland codegen needs a Wayland_DATADIR the base port doesn't expose),
    so it is absent.  plasma-workspace (systemtray, kcms/colors) calls it for
    xdg-activation tokens and window export.  This no-op stub lets that compile
    and link; activation/export simply do nothing (requestXdgActivationToken
    still emits an empty token so callers don't stall).  Built into
    libKF6WindowSystem when the wayland backend is off.

    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#ifndef MINIX_KWAYLANDEXTRAS_STUB_H
#define MINIX_KWAYLANDEXTRAS_STUB_H

#include <QObject>
#include <QWindow>

#include <kwindowsystem_export.h>

class KWINDOWSYSTEM_EXPORT KWaylandExtras : public QObject
{
    Q_OBJECT
public:
    static KWaylandExtras *self();
    Q_INVOKABLE static void requestXdgActivationToken(QWindow *win, uint32_t serial, const QString &app_id);
    Q_INVOKABLE static quint32 lastInputSerial(QWindow *window);
    Q_INVOKABLE static void exportWindow(QWindow *window);
    Q_INVOKABLE static void unexportWindow(QWindow *window);

Q_SIGNALS:
    void xdgActivationTokenArrived(int serial, const QString &token);
    void windowExported(QWindow *window, const QString &handle);

private:
    KWaylandExtras() = default;
};

#endif /* MINIX_KWAYLANDEXTRAS_STUB_H */
