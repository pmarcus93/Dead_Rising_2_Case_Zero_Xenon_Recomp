#pragma once

// Keep the guest's cached refresh rate in step with a live Frame Cap change.
// See refresh_rate_sync.cpp for the derivation.
void RefreshRate_SyncGuest(float hz);
