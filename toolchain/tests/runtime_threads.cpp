/*
 * Project Tsukasa - Hosted C++ thread and TLS guest test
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


#include <thread>

static thread_local int value = 17;

int main()
{
    int result = 0;
    value = 31;
    std::thread worker([&result] {
        if (value == 17) {
            value = 42;
            result = value;
        }
    });
    worker.join();
    return result == 42 && value == 31 ? 0 : 1;
}
