#pragma once

#include "hash.h"

std::unique_ptr<Hasher> CreateCngHasher(LPCWSTR algorithm);
