/*
    MINIX no-op implementation of the KWaylandExtras stub.  See kwaylandextras.h.
    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#include "kwaylandextras.h"

KWaylandExtras *KWaylandExtras::self()
{
    static KWaylandExtras instance;
    return &instance;
}

void KWaylandExtras::requestXdgActivationToken(QWindow *, uint32_t serial, const QString &)
{
    // No compositor-side activation; hand back an empty token so callers proceed.
    Q_EMIT self()->xdgActivationTokenArrived(static_cast<int>(serial), QString());
}

quint32 KWaylandExtras::lastInputSerial(QWindow *) { return 0; }
void KWaylandExtras::exportWindow(QWindow *) { }
void KWaylandExtras::unexportWindow(QWindow *) { }
