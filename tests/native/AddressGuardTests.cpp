// SPDX-License-Identifier: Apache-2.0
#include "AddressGuard.h"
#include <array>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace ScalerPhone;
struct Entry { std::uint64_t id, offset; };

int main(int argc, char** argv)
{
    const std::array entries{Entry{2, 0x20}, Entry{9, 0x80}, Entry{9, 0x81}, Entry{5, 0x90}};
    if (CheckedAddress(entries, 2, 0x20, 0x1000, 0x100, 5) != 0x1020) return 1;
    if (CheckedAddress(entries, 3, 0x20, 0x1000, 0x100, 5)) return 2;
    if (CheckedAddress(entries, 9, 0x80, 0x1000, 0x100, 1)) return 3;
    if (CheckedAddress(entries, 5, 0x91, 0x1000, 0x100, 1)) return 4;
    if (CheckedAddress(entries, 5, 0x90, 0x1000, 0x91, 2)) return 5;
    if (CheckedAddress(entries, 5, 0x90, UINTPTR_MAX - 1, 0x200, 1)) return 6;
    const std::array<unsigned char, 33> se{1,0,0,0, 1,0,0,0, 5,0,0,0, 97,0,0,0, 0,0,0,0, 0,0,0,0,
        8,0,0,0, 1,0,0,0, 0x11};
    if (!AddressLibraryStructureOkay(se, 1, {1,5,97,0})) return 7;
    if (AddressLibraryStructureOkay(std::span(se).first(32), 1, {1,5,97,0})) return 8;
    if (AddressLibraryStructureOkay(se, 2, {1,6,1170,0})) return 9;
    if (AddressLibraryStructureOkay({}, 1, {1,5,97,0})) return 10;
    auto incomplete = se;
    incomplete.back() = 0;
    if (AddressLibraryStructureOkay(incomplete, 1, {1,5,97,0})) return 12;
    incomplete.back() = 0x1F;
    if (AddressLibraryStructureOkay(incomplete, 1, {1,5,97,0})) return 13;
    auto ae = se;
    ae[0] = 2; ae[8] = 6; ae[12] = 146; ae[13] = 4;
    if (!AddressLibraryStructureOkay(ae, 2, {1,6,1170,0})) return 14;
    const std::array<unsigned char, 3> actual{0x48, 0x8b, 0xcb};
    if (!AddressSignatureMatches(actual, actual) ||
        AddressSignatureMatches(actual, std::array<unsigned char, 3>{0x48, 0x90, 0xcb})) return 11;
    // Optional genuine local fixtures, never distributed with the project.
    if (argc == 3) {
        for (int i = 1; i != 3; ++i) {
            std::ifstream file(argv[i], std::ios::binary);
            const std::vector<unsigned char> bytes{
                std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
            const std::array<std::uint32_t, 4> expected = i == 1 ?
                std::array<std::uint32_t, 4>{1, 5, 97, 0} : std::array<std::uint32_t, 4>{1, 6, 1170, 0};
            if (!file || !AddressLibraryStructureOkay(bytes, static_cast<std::uint32_t>(i), expected)) return 15;
            if (AddressLibraryStructureOkay(std::span(bytes).first(bytes.size() - 1),
                    static_cast<std::uint32_t>(i), expected)) return 16;
            std::cout << "PASS Address Library " << expected[1] << '.' << expected[2]
                      << " complete; truncated in-memory control rejected\n";
        }
    } else if (argc != 1) return 17;
    return 0;
}
