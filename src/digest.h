#pragma once

#include "hash.h"

bool CpuHasShaNi();
std::unique_ptr<Hasher> CreateDigestHasher(Backend backend);
