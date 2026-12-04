/*
    MINIX no-op stand-in for KWindowSystem's KX11Extras.

    KX11Extras is the X11-only half of KWindowSystem (built with KWINDOWSYSTEM_X11);
    MINIX has no X11, so it is absent.  plasma-workspace references KX11Extras in
    ~16 files, always behind a runtime `KWindowSystem::isPlatformX11()` check which
    is false on Wayland -- so the calls are dead, but the symbols must still exist
    to compile and link.  This standalone stub provides the public API only (no
    private X11 d-pointer); every method is a no-op returning a default, and the
    signals are declared so connect()s compile.  It is compiled into
    libKF6WindowSystem when the X11 backend is off.

    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#ifndef MINIX_KX11EXTRAS_STUB_H
#define MINIX_KX11EXTRAS_STUB_H

#include <QObject>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QStringList>
#include <QWindow>

#include <kwindowsystem_export.h>

#include "netwm_def.h"

// NETWinInfo is declared in the X11-only netwm.h; a forward declaration suffices
// for the no-op icon() overload's pointer parameter.
class NETWinInfo;

class KWINDOWSYSTEM_EXPORT KX11Extras : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool compositingActive READ compositingActive NOTIFY compositingChanged)

public:
    static KX11Extras *self();

    static QList<WId> windows();
    static bool hasWId(WId id);
    static QList<WId> stackingOrder();
    static WId activeWindow();
    static void activateWindow(WId win, long time = 0);
    static void forceActiveWindow(WId win, long time = 0);
    Q_INVOKABLE static void forceActiveWindow(QWindow *window, long time = 0);
    static bool compositingActive();
    static int currentDesktop();
    static int numberOfDesktops();
    static void setCurrentDesktop(int desktop);
    static void setOnAllDesktops(WId win, bool b);
    static void setOnDesktop(WId win, int desktop);
    static void setOnActivities(WId win, const QStringList &activities);
    static QPixmap icon(WId win, int width = -1, int height = -1, bool scale = false);
    static QPixmap icon(WId win, int width, int height, bool scale, int flags);
    static QPixmap icon(WId win, int width, int height, bool scale, int flags, NETWinInfo *info);
    static void minimizeWindow(WId win);
    static void unminimizeWindow(WId win);
    static QRect workArea(int desktop = -1);
    static QRect workArea(const QList<WId> &excludes, int desktop = -1);
    static QString desktopName(int desktop);
    static void setDesktopName(int desktop, const QString &name);
    static QString readNameProperty(WId window, unsigned long atom);
    static bool mapViewport();
    static void setExtendedStrut(WId win,
                                 qreal left_width,
                                 qreal left_start,
                                 qreal left_end,
                                 qreal right_width,
                                 qreal right_start,
                                 qreal right_end,
                                 qreal top_width,
                                 qreal top_start,
                                 qreal top_end,
                                 qreal bottom_width,
                                 qreal bottom_start,
                                 qreal bottom_end);
    static void setStrut(WId win, qreal left, qreal right, qreal top, qreal bottom);
    static void setType(WId win, NET::WindowType windowType);
    static void clearState(WId win, NET::States state);
    static void setState(WId win, NET::States state);
    static bool showingDesktop();
    static void setShowingDesktop(bool showing);

Q_SIGNALS:
    void currentDesktopChanged(int desktop);
    void windowAdded(WId id);
    void windowRemoved(WId id);
    void activeWindowChanged(WId id);
    void desktopNamesChanged();
    void numberOfDesktopsChanged(int num);
    void workAreaChanged();
    void strutChanged();
    void stackingOrderChanged();
    void windowChanged(WId id, NET::Properties properties, NET::Properties2 properties2);
    void compositingChanged(bool enabled);
    void showingDesktopChanged(bool showing);

private:
    KX11Extras() = default;
};

#endif /* MINIX_KX11EXTRAS_STUB_H */
