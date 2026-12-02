/*
    MINIX synthesised stand-in for KScreenLocker's ksldapp.h.

    We do not build kscreenlocker on MINIX (its greeter is a kwin/PAM-bound
    lock screen; see docs/ROADMAP.md).  plasma-workspace's ksmserver is the only
    consumer of the library: it calls KSldApp::self()->initialize() and
    ->lock(EstablishLock::Immediate) to drive screen locking.  This header + the
    tiny stub library satisfy that link; the calls are no-ops, so "lock session"
    does nothing until a real MINIX lock backend exists.

    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#pragma once

#include <QObject>

namespace ScreenLocker
{

enum class EstablishLock {
    Immediate,
    Delayed,
    DefaultToSwitchUser,
};

// Deliberately a plain QObject subclass (no Q_OBJECT): ksmserver uses only the
// three methods below and connects no signals, so no meta-object is needed and
// the stub builds without moc.
class KSldApp : public QObject
{
public:
    static KSldApp *self();

    void initialize();
    void lock(EstablishLock establishLock, int attemptCount = 0);

private:
    KSldApp() = default;
};

} // namespace ScreenLocker
