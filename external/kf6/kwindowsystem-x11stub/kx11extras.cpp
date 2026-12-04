/*
    MINIX no-op implementation of the KX11Extras stub.  See kx11extras.h.
    Every method is a dead no-op: on Wayland KWindowSystem::isPlatformX11() is
    false, so plasma-workspace never actually calls these.
    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#include "kx11extras.h"

KX11Extras *KX11Extras::self()
{
    static KX11Extras instance;
    return &instance;
}

QList<WId> KX11Extras::windows() { return {}; }
bool KX11Extras::hasWId(WId) { return false; }
QList<WId> KX11Extras::stackingOrder() { return {}; }
WId KX11Extras::activeWindow() { return 0; }
void KX11Extras::activateWindow(WId, long) { }
void KX11Extras::forceActiveWindow(WId, long) { }
void KX11Extras::forceActiveWindow(QWindow *, long) { }
bool KX11Extras::compositingActive() { return false; }
int KX11Extras::currentDesktop() { return 1; }
int KX11Extras::numberOfDesktops() { return 1; }
void KX11Extras::setCurrentDesktop(int) { }
void KX11Extras::setOnAllDesktops(WId, bool) { }
void KX11Extras::setOnDesktop(WId, int) { }
void KX11Extras::setOnActivities(WId, const QStringList &) { }
QPixmap KX11Extras::icon(WId, int, int, bool) { return {}; }
QPixmap KX11Extras::icon(WId, int, int, bool, int) { return {}; }
QPixmap KX11Extras::icon(WId, int, int, bool, int, NETWinInfo *) { return {}; }
void KX11Extras::minimizeWindow(WId) { }
void KX11Extras::unminimizeWindow(WId) { }
QRect KX11Extras::workArea(int) { return {}; }
QRect KX11Extras::workArea(const QList<WId> &, int) { return {}; }
QString KX11Extras::desktopName(int) { return {}; }
void KX11Extras::setDesktopName(int, const QString &) { }
QString KX11Extras::readNameProperty(WId, unsigned long) { return {}; }
bool KX11Extras::mapViewport() { return false; }
void KX11Extras::setExtendedStrut(WId, qreal, qreal, qreal, qreal, qreal, qreal, qreal, qreal, qreal, qreal, qreal, qreal) { }
void KX11Extras::setStrut(WId, qreal, qreal, qreal, qreal) { }
void KX11Extras::setType(WId, NET::WindowType) { }
void KX11Extras::clearState(WId, NET::States) { }
void KX11Extras::setState(WId, NET::States) { }
bool KX11Extras::showingDesktop() { return false; }
void KX11Extras::setShowingDesktop(bool) { }
