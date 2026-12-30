// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// The data service itself for test_calls.h. The three questions the board asks it go by other names, so that the older tests
// in test_full.c keep answering them by hand.
#define dmrDataServiceIsBusy real_data_busy
#define dmrDataServicePendingIsOwn real_data_pending_own
#define dmrDataServiceTxStartingName real_data_name
#include "../../../core/dmr/dmrDataService.c"
