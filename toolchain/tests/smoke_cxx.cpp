/*
 * Project Tsukasa - Hosted C++20 Toolchain Smoke Test (STL and Exceptions)
 *
 * Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
 *
 * Project Tsukasa was created and is maintained by frosty (@enafrosty).
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. See the top-level LICENSE file.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */

#include <stdexcept>
#include <string>
#include <vector>

#ifndef __TSUKASA__
#error "__TSUKASA__ must be predefined"
#endif

#ifdef __linux__
#error "__linux__ must not be predefined"
#endif

struct Probe {
    int id;
    explicit Probe(int v) : id(v) {}
};

static int might_throw(bool fail)
{
    std::vector<int> nums = { 10, 20, 30 };
    std::string label = "tsukasa-cxx";
    if (fail) {
        throw std::runtime_error(label);
    }
    return nums.at(2);
}

int main()
{
    int caught = 0;
    try {
        (void)might_throw(true);
    } catch (const std::runtime_error &e) {
        std::string msg(e.what());
        caught = msg.empty() ? 0 : 1;
    }

    Probe p(42);
    return (caught == 1 && p.id == 42) ? 0 : 1;
}
