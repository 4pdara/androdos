#include "tls.hpp"
#include <array>
#include <barrier>
#include <cstring>
#include <iostream>
#include <set>
#include <thread>

using namespace androdos;
int main() {
    unsigned checks = 0;
    auto require = [&](bool good) { if (!good) throw std::runtime_error("TLS storage check failed"); ++checks; };
    auto reject = [&](std::vector<TlsTemplate> templates) {
        try { TlsDomain domain(std::move(templates)); }
        catch (const ElfError&) { ++checks; return; }
        throw std::runtime_error("Invalid TLS template accepted");
    };
    try {
        reject({{{1, 2}, 1, 1}}); reject({{{}, 1, 3}}); reject({{{}, 262145, 1}});
        reject(std::vector<TlsTemplate>(33));
        reject(std::vector<TlsTemplate>(5, TlsTemplate{{}, 262144, 1}));
        TlsDomain domain({{{37}, 128, 64}, {}, {{91}, 256, 256}});
        require(domain.modules() == 2 && domain.live_bindings() == 0 && TlsBinding::current() == nullptr);
        {
            TlsBinding main(domain);
            require(TlsBinding::current() == &main && domain.live_bindings() == 1);
            auto* first = static_cast<uint8_t*>(main.address({1, 0}));
            auto* second = static_cast<uint8_t*>(main.address({3, 0}));
            require(first && second && first[0] == 37 && second[0] == 91);
            require(reinterpret_cast<uintptr_t>(first) % 64 == 0 && reinterpret_cast<uintptr_t>(second) % 256 == 0);
            for (unsigned i = 1; i < 128; ++i) require(first[i] == 0);
            require(main.address({0, 0}) == nullptr && main.address({2, 0}) == nullptr &&
                    main.address({4, 0}) == nullptr && main.address({1, 128}) == nullptr && main.address({1, UINT64_MAX}) == nullptr);
            require(main.address({1, 127}) == first + 127);
            bool duplicate = false;
            try { TlsBinding again(domain); } catch (const ElfError&) { duplicate = true; }
            require(duplicate && domain.live_bindings() == 1);
            first[0] = 99;
            std::barrier gate(4);
            std::array<std::thread, 3> workers;
            std::array<uintptr_t, 3> addresses{};
            std::array<bool, 3> passed{};
            for (size_t n = 0; n < workers.size(); ++n) workers[n] = std::thread([&, n] {
                TlsBinding binding(domain);
                auto* data = static_cast<uint8_t*>(binding.address({1, 0}));
                addresses[n] = reinterpret_cast<uintptr_t>(data);
                passed[n] = data[0] == 37 && data[1] == 0;
                gate.arrive_and_wait();
                for (unsigned i = 0; i < 10000; ++i) {
                    data[0] = static_cast<uint8_t>(n + 1);
                    passed[n] = passed[n] && data[0] == n + 1;
                }
                gate.arrive_and_wait();
            });
            gate.arrive_and_wait(); require(domain.live_bindings() == 4);
            gate.arrive_and_wait();
            for (auto& worker : workers) worker.join();
            std::set<uintptr_t> unique{reinterpret_cast<uintptr_t>(first)};
            for (size_t i = 0; i < workers.size(); ++i) require(passed[i] && unique.insert(addresses[i]).second);
            require(first[0] == 99 && domain.live_bindings() == 1);
            std::barrier limit_gate(8);
            std::array<std::thread, 7> holders;
            for (auto& thread : holders) thread = std::thread([&] {
                TlsBinding binding(domain); limit_gate.arrive_and_wait(); limit_gate.arrive_and_wait();
            });
            limit_gate.arrive_and_wait(); require(domain.live_bindings() == 8);
            bool limited = false;
            std::thread ninth([&] {
                try { TlsBinding binding(domain); }
                catch (const ElfError& e) { limited = std::string(e.what()).find("limit") != std::string::npos; }
            });
            ninth.join(); require(limited && domain.live_bindings() == 8);
            limit_gate.arrive_and_wait(); for (auto& thread : holders) thread.join();
            require(domain.live_bindings() == 1);
        }
        require(domain.live_bindings() == 0 && TlsBinding::current() == nullptr);
        for (unsigned i = 0; i < 1000; ++i) {
            { TlsBinding binding(domain);
              auto* p = static_cast<uint8_t*>(binding.address({1, 0}));
              require(p[0] == 37 && p[1] == 0); p[0] = 250; p[1] = 255; }
            require(domain.live_bindings() == 0 && TlsBinding::current() == nullptr);
        }
        TlsDomain bss({{{}, 16, 8}});
        { TlsBinding binding(bss); require(*static_cast<uint64_t*>(binding.address({1, 0})) == 0); }
        std::cout << "TLS storage checks passed: " << checks << "\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
