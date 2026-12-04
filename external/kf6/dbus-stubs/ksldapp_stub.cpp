/*
    MINIX stub implementation of ScreenLocker::KSldApp.  No-op lock/initialize;
    see ksldapp.h for why.
    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#include "ksldapp.h"

namespace ScreenLocker
{

KSldApp *KSldApp::self()
{
    static KSldApp instance;
    return &instance;
}

void KSldApp::initialize()
{
}

void KSldApp::lock(EstablishLock establishLock, int attemptCount)
{
    Q_UNUSED(establishLock);
    Q_UNUSED(attemptCount);
}

} // namespace ScreenLocker
