#pragma once

#include "hash.h"

std::unique_ptr<Hasher> CreateDigestHasher(Backend backend);
