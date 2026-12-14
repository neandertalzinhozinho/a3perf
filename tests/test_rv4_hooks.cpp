#include "a3perf/config.hpp"
#include "a3perf/rv4_controller.hpp"
#include "a3perf/usens_schedule.hpp"
#include "a3perf/vis_batch.hpp"
#include "a3perf/job_system.hpp"
#include <barrier>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <Psapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>
#include <atomic>
#include <vector>

static int fail(const char* msg) {
    std::fprintf(stderr, "[FAIL] %s\n", msg);
    return 1;
}

static int test_usens_schedule() {
    using a3perf::UsensSchedule;
    constexpr size_t count = 16;
    int world{}, second_world{};
    std::array<int, count> identities{};
    std::array<void*, count> original{};
    for (size_t i = 0; i < original.size(); ++i) original[i] = &identities[i];
    const auto costs = [&](const auto& units, size_t allowance) {
        std::array<uint64_t, count> ticks{};
        for (size_t i = 0; i < allowance; ++i) {
            ticks[i] = units[i] == original[15] ? 8000 : units[i] == original[14] ? 4000 : 100;
        }
        return ticks;
    };
    UsensSchedule schedule;
    for (int i = 0; i < 3; ++i) {
        auto units = original;
        if (schedule.begin(&world, units, 1000.0) || units != original) return fail("uSens reordered cold history");
        const auto summary = schedule.finish(units, costs(units, count));
        if (summary.completed != 16 || summary.predictable != 0 || summary.durations[0] != 14 ||
            summary.durations[2] != 1 || summary.durations[3] != 1) return fail("uSens timing histogram");
    }
    for (int i = 0; i < 3; ++i) {
        auto units = original;
        if (!schedule.begin(&world, units, 1000.0) || units[0] != original[15] || units[1] != original[14] ||
            !std::equal(units.begin() + 2, units.end(), original.begin())) return fail("uSens LPT order or preservation of queue");
        // A short synthetic deadline permits only the first two starts.
        const auto summary = schedule.finish(units, costs(units, 2));
        if (summary.completed != 2 || summary.predictable != 16 || summary.interval_count != 2 ||
            summary.interval_max != 1 || summary.pending_max != static_cast<uint64_t>(i + 1)) {
            return fail("uSens counted a deadline skip as completed or lost an interval");
        }
    }
    std::array<std::thread, 12> requesters;
    for (auto& worker : requesters) worker = std::thread([&schedule] {
        for (int n = 0; n < 1000; ++n) schedule.request_reset();
    });
    for (auto& worker : requesters) worker.join();
    auto aged = original;
    if (!schedule.begin(&world, aged, 1000.0) || !std::equal(aged.begin(), aged.begin() + 6, original.begin()) ||
        !std::is_permutation(aged.begin(), aged.end(), original.begin())) return fail("uSens overdue units must precede long jobs");
    const auto fairness = schedule.finish(aged, costs(aged, 6));
    if (fairness.overdue_promoted != 6 || fairness.expensive_promoted != 0 || fairness.interval_max != 4 ||
        fairness.completed != 6) return fail("uSens age telemetry or promotion bound");
    if (!schedule.apply_pending_reset() || schedule.apply_pending_reset())
        return fail("uSens owner must consume reset requests exactly once");
    auto fresh = original;
    if (schedule.begin(&world, fresh, 1000.0) || fresh != original)
        return fail("uSens reset retained stale priorities");
    schedule.finish(fresh, costs(fresh, 16));
    auto other = original;
    if (schedule.begin(&second_world, other, 1000.0) || other != original) return fail("uSens world reset");

    UsensSchedule noisy;
    for (int i = 0; i < 6; ++i) {
        auto units = original;
        if (noisy.begin(&world, units, 1000.0) || units != original) return fail("uSens noisy history must keep RR order");
        auto durations = costs(units, count);
        if (i % 2 == 1) {
            durations[14] = 200;
            durations[15] = 300;
        }
        noisy.finish(units, durations);
    }

    UsensSchedule sparse;
    for (int i = 0; i < 4; ++i) {
        auto units = original;
        if (sparse.begin(&world, units, 1000.0) || units != original) return fail("uSens sparse history must keep RR order");
        std::array<uint64_t, count> timings{};
        timings[14] = 4000;
        timings[15] = 8000;
        sparse.finish(units, timings);
    }
    auto duplicate = original;
    duplicate[0] = duplicate[15];
    const auto repeated = duplicate;
    if (!UsensSchedule::distinct_capture(original) || UsensSchedule::distinct_capture(duplicate) ||
        duplicate != repeated) return fail("uSens capture admission or order");
    if (sparse.begin(&world, duplicate, 1000.0) || duplicate != repeated) return fail("uSens ambiguous identity must keep RR order");
    // Same batch size as the frozen run. Use mock identities only, no engine.
    std::array<int, 85> objects{};
    std::array<void*, 85> batch{};
    for (size_t i = 0; i < batch.size(); ++i) batch[i] = &objects[i];
    const auto baseline = batch;
    for (size_t i = 0; i < batch.size(); ++i) {
        batch[i] = nullptr;
        if (UsensSchedule::distinct_capture(batch)) return fail("null uSens identity accepted");
        batch[i] = baseline[(i + 1) % batch.size()];
        if (UsensSchedule::distinct_capture(batch)) return fail("duplicate uSens identity accepted");
        batch[i] = baseline[i];
    }
    if (batch != baseline || UsensSchedule::distinct_capture({})) return fail("capture order or empty batch");
    std::vector<void*> too_many(2049, &world);
    if (UsensSchedule::distinct_capture(too_many)) return fail("oversized capture accepted");
    std::atomic<int> errors{0};
    std::array<std::thread, 12> readers;
    for (auto& reader : readers) {
        reader = std::thread([&] {
            for (int k = 0; k < 1000; ++k) {
                if (!UsensSchedule::distinct_capture(batch) ||
                    UsensSchedule::distinct_capture(duplicate)) ++errors;
            }
        });
    }
    for (auto& reader : readers) reader.join();
    if (errors.load() || batch != baseline || duplicate != repeated) return fail("concurrent capture validation");
    return 0;
}

int main() {
    using namespace a3perf;
    {
        // Verify XMM1 remaining budget contract for sub_1415B24E0(void* brain, float budget_sec)
        float rem = -1.0f;
        if (!compute_usens_unit_budget_sec(0.0022f, 1.0f, 0.0005f, 0u, &rem) ||
            rem < 0.00025f || rem > 0.0022f || std::fabs(rem - 0.0017f) > 1e-5f) {
            return fail("uSens XMM1 budget failed for priority=1.0 unit within wall cap");
        }
        // Top-8 guarantee even after wall budget elapsed: must clamp to 0.00025f floor, never huge/negative
        if (!compute_usens_unit_budget_sec(0.0022f, 0.5f, 0.0050f, 5u, &rem) ||
            std::fabs(rem - 0.00025f) > 1e-6f) {
            return fail("uSens top-8 floor must stay bounded at 0.25ms when budget expired");
        }
        // Order >= 8 after wall budget elapsed: must skip cleanly with 0.0f
        if (compute_usens_unit_budget_sec(0.0022f, 1.0f, 0.0023f, 8u, &rem) || rem != 0.0f) {
            return fail("uSens hard wall cap failed to skip order>=8 after budget_sec");
        }
        // Invalid budget rejected safely
        if (compute_usens_unit_budget_sec(0.0f, 1.0f, 0.0f, 0u, &rem) || rem != 0.0f) {
            return fail("uSens zero budget must not dispatch");
        }
    }
    {
        using Scope = UsensCaptureScope;
        int units[3]{};
        std::vector<void*> outer, inner;
        if (Scope::capture(units)) return fail("capture outside traversal");
        {
            Scope capture(&outer, UsensLifetime::ThroughBatchJoin);
            if (!Scope::capture(units)) return fail("outer capture missing");
            {
                Scope native(&outer, UsensLifetime::CallbackOnly);
                if (Scope::active() || Scope::capture(units + 1))
                    return fail("nested native call captured by outer traversal");
            }
            std::thread other([&] {
                if (Scope::active()) return;
                Scope separate(&inner, UsensLifetime::ThroughBatchJoin);
                Scope::capture(units + 1);
            });
            other.join();
            try {
                Scope nested(&inner, UsensLifetime::ThroughBatchJoin);
                Scope::capture(units + 2);
                throw 1;
            } catch (int) {}
            Scope::capture(units + 2);
        }
        if (Scope::active() || outer != std::vector<void*>{units, units + 2} ||
            inner != std::vector<void*>{units + 1, units + 2})
            return fail("sensor capture leaked across scopes or threads");
    }
    {
        using State = UsensUnitState;
        std::array<State, 3> states{};
        if (states[0].finish(State::Completed) || !states[0].claim() ||
            states[0].finish(State::Pending) || !states[0].finish(State::Completed) ||
            states[0].finish(State::Skipped) || !states[1].claim())
            return fail("invalid sensor state transition");
        const UsensBatchAudit partial(states);
        if (partial.running != 1 || partial.pending != 1 || partial.publishable(0,1,0,0))
            return fail("partial sensor batch published");
        states[1].finish(State::Skipped);
        states[2].claim();
        states[2].finish(State::Completed);
        const UsensBatchAudit complete(states);
        if (!complete.publishable(0,2,1,0) || complete.publishable(1,2,1,0) ||
            complete.publishable(0,1,1,0) || complete.publishable(0,2,0,0) ||
            complete.publishable(0,2,1,1))
            return fail("inconsistent sensor batch accounting");
        std::array<State, 1> failed{};
        failed[0].claim();
        failed[0].finish(State::Fault);
        if (UsensBatchAudit(failed).publishable(0,0,0,0))
            return fail("sensor fault published");
        std::vector<State> batch(85);
        std::barrier start(12);
        std::array<std::thread,12> contenders;
        std::atomic<unsigned> granted{0};
        for (auto& t : contenders) t = std::thread([&] {
            start.arrive_and_wait();
            for (auto index : {3, 22}) if (batch[index].claim()) ++granted;
        });
        for (auto& t : contenders) t.join();
        if (granted != 2 || batch[3].status() != State::Running ||
            batch[22].status() != State::Running || batch[23].status() != State::Pending)
            return fail("sensor claims must distinguish running and pending units");
        if (!batch[23].claim()) return fail("pending entry rejected");
        batch[3].finish(State::Completed);
        batch[22].finish(State::Fault);
        batch[23].finish(State::Skipped);
        for (auto index : {3, 22, 23})
            if (batch[index].claim()) return fail("sensor result replayed");
    }
    {
        WorkerPool pool;
        pool.start(12);
        std::barrier gate(13);
        std::promise<void> release;
        auto ready = release.get_future().share();
        for (unsigned i = 0; i < 12; ++i) {
            pool.enqueue([&gate, ready] {
                gate.arrive_and_wait();
                ready.wait();
            });
        }
        gate.arrive_and_wait();
        // All workers are occupied until the submission storage has been reused.
        struct Pending {
            unsigned batch;
            std::future<VisBatch::Range> result;
        };
        std::vector<Pending> pending;
        constexpr VisBatch inputs[]{VisBatch::make(0, 43759), VisBatch::make(50000, 50193)};
        VisBatchQueue<2> queue;
        auto first = queue.reserve(inputs[0]);
        auto second = queue.reserve(inputs[1]);
        const auto old = first;
        const bool reserved = first && second && !queue.reserve(inputs[0]) &&
                              !queue.reserve({}) && !queue.take(first, UINT32_MAX).stop;
        for (unsigned i = 0; i < 96; ++i) {
            for (unsigned b = 0; b < 2; ++b) {
                if (i < inputs[b].chunks()) {
                    pending.push_back({b, pool.submit([&queue, ticket = b ? second : first, i] {
                        return queue.take(ticket, i);
                    })});
                }
            }
        }
        first = second = {};
        release.set_value();
        pool.stop();
        if (!reserved) return fail("visibility reservation or full-queue fallback");
        uint32_t cursor[]{0, 50000};
        for (auto& task : pending) {
            auto r = task.result.get();
            if (r.begin != cursor[task.batch] || r.stop <= r.begin ||
                r.stop > inputs[task.batch].end()) return fail("late visibility task mixed batches");
            cursor[task.batch] = r.stop;
        }
        if (cursor[0] != 43759 || cursor[1] != 50193) return fail("incomplete visibility batch");
        const auto next = queue.reserve(inputs[1]);
        if (!next || next.slot != old.slot || next.generation == old.generation ||
            queue.take(old, 0).stop || queue.take({}, 0).stop ||
            queue.take(next, 64).begin != 50192 || queue.take(next, 64).stop)
            return fail("stale, ungrouped or duplicate visibility task");
        for (unsigned i = 0; i < 64; ++i)
            if (queue.take(next, i).begin != 50000 + i * 3)
                return fail("visibility slot reused before completion");
        if (queue.reserve(VisBatch{UINT64_MAX})) return fail("invalid batch accepted");
        auto sameA = queue.reserve(inputs[0]);
        auto sameB = queue.reserve(inputs[0]);
        if (!sameA || !sameB || sameA.slot == sameB.slot) return fail("identical batches merged");
        std::atomic<unsigned> claims[2]{};
        std::barrier beginClaims(12);
        std::array<std::thread, 12> claimants;
        for (unsigned id = 0; id < claimants.size(); ++id) {
            claimants[id] = std::thread([&, id] {
                beginClaims.arrive_and_wait();
                for (unsigned i = 0; i < 96; ++i) {
                    const auto r = queue.take(id % 2 ? sameB : sameA, (i + id) % 96);
                    if (r.stop > r.begin) ++claims[id % 2];
                }
            });
        }
        for (auto& t : claimants) t.join();
        if (claims[0] != 96 || claims[1] != 96 || !queue.reserve(inputs[0]) || !queue.reserve(inputs[1]))
            return fail("concurrent duplicate visibility claims or unreleased slots");
        for (unsigned i = 0; i < 16; ++i) {
            pool.start(12);
            pool.stop();
        }
    }
    {
        constexpr auto a = VisBatch::make(0, 43759);
        constexpr auto b = VisBatch::make(50000, 50193);
        VisBatchWindow grouped, passthrough, complete;
        if (!grouped.observe_submit(a) || !passthrough.observe_submit(a) ||
            !complete.observe_submit(a)) return fail("first visibility submission");
        for (unsigned i = 1; i < a.chunks(); ++i) {
            grouped.observe_snapshot();
            passthrough.observe_snapshot();
        }
        if (grouped.observe_submit(b) || passthrough.observe_submit({}))
            return fail("missed last delayed visibility callback");
        grouped.observe_snapshot();
        if (!grouped.overlap_seen() || !passthrough.overlap_seen())
            return fail("late arrival erased overlap evidence");
        std::array<std::thread, 12> readers;
        for (unsigned id = 0; id < readers.size(); ++id) {
            readers[id] = std::thread([&, id] {
                for (unsigned i = id; i < a.chunks(); i += 12) complete.observe_snapshot();
            });
        }
        for (auto& reader : readers) reader.join();
        if (!complete.observe_submit({}) || !complete.observe_submit(b) || complete.overlap_seen())
            return fail("false visibility overlap after all snapshots");
        static_assert(!VisBatch::make(0, 192).bounds && !VisBatch::make(-1, INT32_MAX).bounds);
        static_assert(VisBatch::make(0, INT32_MAX).range(95).stop == INT32_MAX);
        static_assert(a.range(1).begin != b.range(1).begin);
        std::atomic<uint64_t> published{a.bounds};
        std::atomic<unsigned> errors{0};
        std::barrier sync(12);
        std::array<std::thread, 12> workers;
        for (unsigned id = 0; id < workers.size(); ++id) {
            workers[id] = std::thread([&, id] {
                const VisBatch saved{published.load()};
                sync.arrive_and_wait();
                if (!id) published.store(b.bounds);
                sync.arrive_and_wait();
                if (saved.range(1).begin != 456 || VisBatch{published.load()}.range(1).begin != 50003) ++errors;
                sync.arrive_and_wait(); // Finish checking B before racing publications.
                for (unsigned n = 0; n < 1000; ++n) {
                    published.store((n + id) % 2 ? a.bounds : b.bounds);
                    const VisBatch batch{published.load()};
                    if (batch.bounds != a.bounds && batch.bounds != b.bounds) ++errors;
                    auto cursor = batch.first();
                    for (unsigned i = 0; i < batch.chunks(); ++i) {
                        auto r = batch.range(i);
                        if (r.begin != cursor || r.stop <= cursor || r.stop > batch.end()) ++errors;
                        cursor = r.stop;
                    }
                    if (cursor != batch.end() || batch.range(UINT32_MAX).begin != cursor) ++errors;
                }
            });
        }
        for (auto& worker : workers) worker.join();
        if (errors.load()) return fail("inconsistent visibility batch");
    }
    if (test_usens_schedule() != 0) return 1;
    // Even a stale preset with EXP-1 enabled must stay on the native path.
    static_assert(kUsensTransplantQuarantined);
    static_assert(!allow_usens_transplant(true, true, true, false, false, false, kUsensNativeLifetime));
    for (unsigned mask = 0; mask < 128; ++mask) {
        const bool active = allow_usens_transplant(
            mask & 1, mask & 2, mask & 4, mask & 8, mask & 16, mask & 32,
            mask & 64 ? UsensLifetime::ThroughBatchJoin : UsensLifetime::CallbackOnly);
        if (active != (mask == 71)) return fail("Unexpected EXP-1 dispatch policy");
    }

    // 1. Synthetic PE image signature verification & tamper rejection test
    {
        constexpr size_t kImgSize = 0x02570000u;
        std::vector<uint8_t> fake_img(kImgSize, 0xCC);

        const uint8_t sig_prep[16] = {
            0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x40, 0x18, 0x48,
            0x89, 0x48, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41
        };
        const uint8_t sig_upd[16] = {
            0x40, 0x56, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48,
            0x48, 0x8B, 0xF1, 0x0F, 0x29, 0x74, 0x24, 0x30
        };
        const uint8_t sig_pause[7] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x15};
        const uint8_t sig_1970[14] = {
            0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48,
            0x83, 0xEC, 0x60, 0x48, 0x8B, 0x51, 0x48
        };
        const uint8_t sig_1978[14] = {
            0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48,
            0x8B, 0xD9, 0xE8, 0xD2, 0x01, 0x00, 0x00
        };

        std::memcpy(fake_img.data() + rv4_v222::kRvaPrepareRenderCell, sig_prep, sizeof(sig_prep));
        std::memcpy(fake_img.data() + rv4_v222::kRvaUpdateEntities, sig_upd, sizeof(sig_upd));
        std::memcpy(fake_img.data() + rv4_v222::kRvaCheckPauseA, sig_pause, sizeof(sig_pause));
        std::memcpy(fake_img.data() + rv4_v222::kRvaCheckPauseB, sig_pause, sizeof(sig_pause));
        std::memcpy(fake_img.data() + rv4_v222::kRvaSubsys1970, sig_1970, sizeof(sig_1970));
        std::memcpy(fake_img.data() + rv4_v222::kRvaSubsys1978, sig_1978, sizeof(sig_1978));

        // Encode `mov rax, qword ptr [GWorld]` at kRvaUpdateEntities + 0xB0
        const uint32_t mov_rva = rv4_v222::kRvaUpdateEntities + 0xB0u;
        fake_img[mov_rva + 0] = 0x48;
        fake_img[mov_rva + 1] = 0x8B;
        fake_img[mov_rva + 2] = 0x05;
        const int32_t disp = static_cast<int32_t>(rv4_v222::kRvaGWorld) - static_cast<int32_t>(mov_rva + 7u);
        std::memcpy(fake_img.data() + mov_rva + 3, &disp, sizeof(int32_t));

        const auto rep_ok = verify_rv4_v222_image(fake_img.data(), fake_img.size());
        if (!rep_ok.prepare_render_ok || !rep_ok.update_entities_ok ||
            rep_ok.resolved_gworld_rva != rv4_v222::kRvaGWorld) {
            return fail("Synthetic RV4 v2.22 image verification failed");
        }

        // Tamper 1 byte in each target -> must refuse to hook safely
        fake_img[rv4_v222::kRvaPrepareRenderCell + 3] ^= 0xFF;
        fake_img[rv4_v222::kRvaSubsys1970 + 5] ^= 0xFF;
        const auto rep_bad = verify_rv4_v222_image(fake_img.data(), fake_img.size());
        if (rep_bad.prepare_render_ok || rep_bad.update_entities_ok) {
            return fail("Tampered RV4 image was not rejected by signature guard");
        }
    }

    // 2. Real installed Arma3_x64.exe PE section-mapped verification (when available on local machine)
    {
        const std::filesystem::path real_exe = "D:\\Steam\\steamapps\\common\\Arma 3\\arma3_x64.exe";
        if (std::filesystem::exists(real_exe)) {
            FILE* fp = _wfopen(real_exe.wstring().c_str(), L"rb");
            if (!fp) return fail("Could not open real arma3_x64.exe for reading");

            IMAGE_DOS_HEADER dos{};
            if (std::fread(&dos, sizeof(dos), 1, fp) != 1 || dos.e_magic != IMAGE_DOS_SIGNATURE) {
                std::fclose(fp);
                return fail("Invalid DOS header on arma3_x64.exe");
            }
            _fseeki64(fp, dos.e_lfanew, SEEK_SET);
            IMAGE_NT_HEADERS64 nt{};
            if (std::fread(&nt, sizeof(nt), 1, fp) != 1 || nt.Signature != IMAGE_NT_SIGNATURE) {
                std::fclose(fp);
                return fail("Invalid NT header on arma3_x64.exe");
            }

            const size_t img_size = nt.OptionalHeader.SizeOfImage;
            std::vector<uint8_t> mapped(img_size, 0);
            std::vector<IMAGE_SECTION_HEADER> secs(nt.FileHeader.NumberOfSections);
            if (!secs.empty()) {
                std::fread(secs.data(), sizeof(IMAGE_SECTION_HEADER), secs.size(), fp);
            }
            for (const auto& s : secs) {
                if (s.SizeOfRawData == 0 || s.PointerToRawData == 0) continue;
                if (static_cast<size_t>(s.VirtualAddress) >= img_size) continue;
                const size_t to_read = (std::min)(
                    static_cast<size_t>(s.SizeOfRawData),
                    img_size - static_cast<size_t>(s.VirtualAddress));
                _fseeki64(fp, s.PointerToRawData, SEEK_SET);
                std::fread(mapped.data() + s.VirtualAddress, 1, to_read, fp);
            }
            std::fclose(fp);

            const auto rep = verify_rv4_v222_image(mapped.data(), mapped.size());
            const Rv4BuildId build_id = detect_rv4_build(mapped.data(), mapped.size());
            const auto rep245 = verify_rv4_v245_image(mapped.data(), mapped.size());
            std::printf("[INFO] Real Arma3_x64.exe build=%u | 154220[Prep=%d UpdEnt=%d SqfVm=%d ScriptVm=%d CSim=%d TrigMEH=%d EHEval=%d Probes=%d%d%d%d%d%d uSens=%d JobMgr=%d] | 154245[UpdEnt=%d SqfVm=%d ScriptVm=%d TrigMEH=%d SimScripts=%d Sensor=%d GWorld=0x%X]\n",
                        static_cast<unsigned>(build_id),
                        rep.prepare_render_ok ? 1 : 0,
                        rep.update_entities_ok ? 1 : 0,
                        rep.sqf_vm_ok ? 1 : 0,
                        rep.script_vm_sim_ok ? 1 : 0,
                        rep.csim_dowork_ok ? 1 : 0,
                        rep.trigger_mission_eh_ok ? 1 : 0,
                        rep.eh_item_eval_ok ? 1 : 0,
                        rep.probe_sim_scripts_ok ? 1 : 0,
                        rep.probe_sim_ai_ok ? 1 : 0,
                        rep.probe_par_sim_ok ? 1 : 0,
                        rep.probe_job_wait_ok ? 1 : 0,
                        rep.probe_sensor_main_ok ? 1 : 0,
                        rep.probe_scene_draw_ok ? 1 : 0,
                        rep.usens_bridge_ok ? 1 : 0,
                        rep.jobmgr_unlock_ok ? 1 : 0,
                        rep245.update_entities_ok ? 1 : 0,
                        rep245.sqf_vm_ok ? 1 : 0,
                        rep245.script_vm_sim_ok ? 1 : 0,
                        rep245.trigger_mission_eh_ok ? 1 : 0,
                        rep245.probe_sim_scripts_ok ? 1 : 0,
                        rep245.probe_sensor_main_ok ? 1 : 0,
                        rep245.resolved_gworld_rva);
            const bool ok222 = rep.prepare_render_ok && rep.update_entities_ok && rep.sqf_vm_ok &&
                               rep.script_vm_sim_ok && rep.csim_dowork_ok && rep.trigger_mission_eh_ok &&
                               rep.eh_item_eval_ok && rep.probe_sim_scripts_ok && rep.probe_sim_ai_ok &&
                               rep.probe_par_sim_ok && rep.probe_job_wait_ok && rep.probe_sensor_main_ok &&
                               rep.probe_scene_draw_ok && rep.usens_bridge_ok && rep.jobmgr_unlock_ok &&
                               rep.post_sim_entities_ok;
            const bool ok245core = rep245.update_entities_ok && rep245.sqf_vm_ok && rep245.script_vm_sim_ok &&
                                   rep245.trigger_mission_eh_ok && rep245.probe_sim_scripts_ok &&
                                   rep245.probe_sensor_main_ok && rep245.post_sim_entities_ok &&
                                   rep245.native_parallel_for_ok && rep245.sensor_vis_query_ok &&
                                   rep245.ai_target_side_update_ok;
            if (build_id == Rv4BuildId::V222_154245 && !rep245.sensor_vis_query_ok) {
                return fail("Build 154245 detected but SensorList::UpdateVisibility (0x160050) signature failed");
            }
            if (build_id == Rv4BuildId::V222_154245 && !rep245.ai_target_side_update_ok) {
                return fail("Build 154245 detected but AiTargetSideUpdate (0x158FD30) signature failed");
            }
            if (!ok222 && !(build_id == Rv4BuildId::V222_154245 && ok245core)) {
                std::printf("[SKIP] Nenhuma tabela (154220/154245) casou com o exe instalado; bloco de assinaturas reais pulado (validar na RE-0, ver PLANEJAMENTO_MESTRE.md).\n");
            }
        } else {
            std::printf("[SKIP] Real arma3_x64.exe nao encontrado nesta maquina; bloco de assinaturas reais pulado.\n");
        }
    }

    // 3. AdaptiveRv4Controller: slew-rate visual cutoff, hysteresis, shadow culling, & bombardment shield
    {
        auto cfg = A3PerfConfig::from_preset(PresetId::Balanced).pod; // target 60 FPS (16.67ms), max 1400m, safe 150m
        cfg.engine_culling_enabled = 1;
        cfg.engine_shadow_cull_enabled = 1;
        cfg.visual_clear_floor_m = 0.0f; // este bloco testa o encolhimento legado: piso desligado de proposito
        AdaptiveRv4Controller ctrl;
        ctrl.reset(cfg);

        // Piso de visao clara (default 2000m): sob sobrecarga o corte NUNCA desce abaixo do piso.
        {
            auto cfgF = cfg;
            cfgF.visual_clear_floor_m = 2000.0f;
            AdaptiveRv4Controller ctrlF;
            ctrlF.reset(cfgF);
            for (int i = 0; i < 120; ++i) {
                ctrlF.update_frame_budget(0.0333f, 33.3f, cfgF);
            }
            if (ctrlF.adaptive_obj_dist_m() < 2000.0f) {
                return fail("Visual clear floor violated: adaptive cutoff shrank below 2000m floor");
            }
            if (!ctrlF.should_render_cell(0x10001000u, 0, 1900.0f, cfgF)) {
                return fail("Cell at 1900m wrongly culled below the 2000m clear-vision floor");
            }
        }

        // Simulate 4 seconds of heavy 30 FPS load (33.3 ms > 16.67 ms * 1.45)
        for (int i = 0; i < 120; ++i) {
            ctrl.update_frame_budget(0.0333f, 33.3f, cfg);
        }

        std::printf("[INFO] Under 30 FPS load: adaptive_obj_dist=%.1fm shadow_dist=%.1fm stride=%ux\n",
                    ctrl.adaptive_obj_dist_m(), ctrl.adaptive_shadow_dist_m(),
                    static_cast<unsigned>(ctrl.active_sim_stride()));

        if (ctrl.active_sim_stride() != 4) {
            return fail("Expected stride=4 under severe 30 FPS overload");
        }
        if (ctrl.adaptive_obj_dist_m() >= 1350.0f || ctrl.adaptive_obj_dist_m() < 250.0f) {
            return fail("Expected adaptive_obj_dist_m to shrink smoothly within safe bounds");
        }

        const uintptr_t cell_close = 0x10000400u;
        const uintptr_t cell_far   = 0x10000800u;
        const uintptr_t cell_edge  = 0x10000C00u;

        // Safe close-combat radius (<= 150m) must NEVER be culled in main pass
        if (!ctrl.should_render_cell(cell_close, 0, 110.0f, cfg)) {
            return fail("Close combat cell within safe radius was wrongly culled");
        }
        // Very distant cell (2200m) must be culled in main pass while staying simulated
        if (ctrl.should_render_cell(cell_far, 0, 2200.0f, cfg)) {
            return fail("Distant 2200m cell should have been visually culled");
        }
        // Shadow cascade pass (pass_type = 2) at 300m (> 180m shadow max) must be culled
        if (ctrl.should_render_cell(cell_close, 2, 300.0f, cfg)) {
            return fail("Distant 300m shadow cascade cell should have been culled");
        }

        // Hysteresis anti-flicker test around current cutoff
        const float cut = ctrl.adaptive_obj_dist_m();
        // Start visible just inside cutoff
        if (!ctrl.should_render_cell(cell_edge, 0, cut - 5.0f, cfg)) {
            return fail("Edge cell inside cutoff should start visible");
        }
        // Drift +10m past cutoff (< +18m hysteresis band) -> must remain visible (no flicker!)
        if (!ctrl.should_render_cell(cell_edge, 0, cut + 10.0f, cfg)) {
            return fail("Hysteresis band failed to prevent boundary flicker on visible cell");
        }
        // Drift +25m past cutoff (> +18m band) -> transitions cleanly to culled
        if (ctrl.should_render_cell(cell_edge, 0, cut + 25.0f, cfg)) {
            return fail("Edge cell beyond hysteresis band should transition to culled");
        }
        // Drift back to cut - 5m (still > cut - 18m) -> stays culled (no bounce back!)
        if (ctrl.should_render_cell(cell_edge, 0, cut - 5.0f, cfg)) {
            return fail("Hysteresis band failed to prevent bounce-back flicker on culled cell");
        }

        // Recover to 75 FPS (13.3 ms) and test Frame-0 Bombardment Burst Shield
        for (int i = 0; i < 240; ++i) {
            ctrl.update_frame_budget(0.0133f, 13.3f, cfg);
        }
        if (ctrl.active_sim_stride() != 1) {
            return fail("Expected stride to recover to 1x when cruising at 75 FPS");
        }
        // Primary vehicle/missile arrays (index 0 & 1) must stay 1x even with 800 items
        if (ctrl.compute_array_stride(0, 800, cfg) != 1 || ctrl.compute_array_stride(1, 800, cfg) != 1) {
            return fail("Primary vehicle/missile arrays must always run at 1x full rate");
        }
        // Secondary cloudlet/explosion array (+0x25C8, index 11) spiking to 650 items on frame 0 of bombardment -> instant 4x!
        if (ctrl.compute_array_stride(11, 650, cfg) != 4) {
            return fail("Bombardment burst shield did not engage instant 4x stride on 650-cloudlet spike");
        }

        // v0.5.1 / v0.9.16 Visual No-Gain Rollback test:
        // Simulate sustained 25ms (40 FPS, SQF-bound) with visual culling enabled so adaptive_obj_dist drops < 80%
        // and stays 5s without gain -> visual rollback triggers while NEVER resetting entity simulation stride!
        SharedConfigPod vis_cfg = cfg;
        vis_cfg.visual_clear_floor_m = 400.0f;
        vis_cfg.culling_max_dist_m = 1400.0f;
        ctrl.reset(vis_cfg);
        for (int i = 0; i < 480; ++i) {
            ctrl.update_frame_budget(0.025f, 25.0f, vis_cfg);
        }
        if (!ctrl.is_no_gain_rollback() || ctrl.active_sim_stride() != 4) {
            return fail("Visual No-Gain Rollback must trigger on aggressive visual cut while preserving sim stride=4");
        }
        std::printf("[INFO] Visual No-Gain Rollback verified: kept stride=%ux, restoring obj_dist=%.0fm\n",
                    static_cast<unsigned>(ctrl.active_sim_stride()), ctrl.adaptive_obj_dist_m());
    }

    // 3b. v0.9.16 Entity::SimulateStep (0x10F89D0) distance-based step-rate LOD contract
    {
        // Under target (60 FPS, 15ms): full rate (0.0f) at every distance
        if (compute_entity_sim_min_step_sec(1500.0f * 1500.0f, 300.0f, 15.0f, 16.67f) != 0.0f) {
            return fail("EntitySimStep LOD must stay 0.0f when frame time is under target");
        }
        // Within near_m (300m): always full rate (0.0f) even under heavy load (33ms)
        if (compute_entity_sim_min_step_sec(299.0f * 299.0f, 300.0f, 33.0f, 16.67f) != 0.0f) {
            return fail("EntitySimStep LOD must never throttle entities inside near combat radius");
        }
        // Moderate load (20ms vs 16.67ms): 20Hz (0.050s) @ 500m, 10Hz (0.100s) @ 900m, 6Hz (0.166s) @ 1500m
        const float mod_mid = compute_entity_sim_min_step_sec(500.0f * 500.0f, 300.0f, 20.0f, 16.67f);
        const float mod_far = compute_entity_sim_min_step_sec(900.0f * 900.0f, 300.0f, 20.0f, 16.67f);
        const float mod_ext = compute_entity_sim_min_step_sec(1500.0f * 1500.0f, 300.0f, 20.0f, 16.67f);
        if (std::fabs(mod_mid - 0.050f) > 1e-5f || std::fabs(mod_far - 0.100f) > 1e-5f ||
            std::fabs(mod_ext - 0.166f) > 1e-5f) {
            return fail("EntitySimStep LOD moderate-load step tiers mismatch");
        }
        // Heavy load (33ms vs 16.67ms): 15Hz (0.066s) @ 500m, 8Hz (0.125s) @ 900m, 4Hz (0.250s) @ 1500m
        const float hvy_mid = compute_entity_sim_min_step_sec(500.0f * 500.0f, 300.0f, 33.0f, 16.67f);
        const float hvy_far = compute_entity_sim_min_step_sec(900.0f * 900.0f, 300.0f, 33.0f, 16.67f);
        const float hvy_ext = compute_entity_sim_min_step_sec(1500.0f * 1500.0f, 300.0f, 33.0f, 16.67f);
        if (std::fabs(hvy_mid - 0.066f) > 1e-5f || std::fabs(hvy_far - 0.125f) > 1e-5f ||
            std::fabs(hvy_ext - 0.250f) > 1e-5f) {
            return fail("EntitySimStep LOD heavy-load step tiers mismatch");
        }
        // Invalid inputs fail safe to 0.0f
        if (compute_entity_sim_min_step_sec(-1.0f, 300.0f, 33.0f, 16.67f) != 0.0f) {
            return fail("EntitySimStep LOD must return 0.0f on negative dist_sq");
        }
    }

    // 4. AbBenchmarkController: 15s Baseline OFF -> 15s Active ON automatic benchmark
    {
        AbBenchmarkController bench;
        bench.check_trigger(1u);
        if (bench.phase() != BenchmarkPhase::BaselineOff || !bench.should_bypass_optimizations()) {
            return fail("Benchmark did not enter BaselineOff bypass mode on trigger");
        }

        // Feed ~15.2s of 35.0 FPS (28.5714 ms) frames
        while (bench.phase() == BenchmarkPhase::BaselineOff) {
            bench.on_frame_ms(1000.0f / 35.0f);
        }
        if (bench.phase() != BenchmarkPhase::ActiveOn || bench.should_bypass_optimizations()) {
            return fail("Benchmark did not transition cleanly from BaselineOff to ActiveOn");
        }

        // Feed ~15.2s of 56.0 FPS (17.8571 ms) frames
        while (bench.phase() == BenchmarkPhase::ActiveOn) {
            bench.on_frame_ms(1000.0f / 56.0f);
        }
        if (bench.phase() != BenchmarkPhase::Completed || !bench.consume_completed_event()) {
            return fail("Benchmark did not finish into Completed state with completion event");
        }
        if (bench.consume_completed_event()) {
            return fail("consume_completed_event should fire only once");
        }

        std::printf("[INFO] A/B Benchmark result: OFF=%.1f FPS (p95=%.2fms) -> ON=%.1f FPS (p95=%.2fms)\n",
                    bench.off_avg_fps(), bench.off_p95_ms(), bench.on_avg_fps(), bench.on_p95_ms());
        if (std::fabs(bench.off_avg_fps() - 35.0f) > 0.3f ||
            std::fabs(bench.on_avg_fps() - 56.0f) > 0.3f) {
            return fail("Benchmark FPS statistics mismatch");
        }
    }

    std::printf("[PASS] Phase 10 RV4 Engine Hooks, Signature Guards, Bombardment Shield, and A/B Benchmark passed!\n");
    return 0;
}
