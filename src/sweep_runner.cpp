#include "socsim/sweep_runner.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <stdexcept>
#include <thread>

#include <nlohmann/json.hpp>

#include "socsim/simulator.hpp"

namespace socsim {

namespace {
// sets one dotted key ("l2.size_bytes" or "max_cycles") in a config JSON object
void set_key(nlohmann::json& cfg, const std::string& key, const nlohmann::json& value) {
    const std::size_t dot = key.find('.');
    if (dot == std::string::npos) {
        cfg[key] = value;
    } else {
        cfg[key.substr(0, dot)][key.substr(dot + 1)] = value;
    }
}

// writes one CSV line: the fields joined by commas
void write_line(std::ostream& out, const std::vector<std::string>& fields) {
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) out << ',';
        out << fields[i];
    }
    out << '\n';
}
}  // namespace

SweepSpec load_sweep(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open sweep: " + path);
    const nlohmann::json j = nlohmann::json::parse(in);

    SweepSpec spec;
    spec.program = j.at("program").get<std::string>();

    // base: a path to a config file, or the config object itself
    nlohmann::json base = nlohmann::json::object();
    if (j.contains("base")) {
        const nlohmann::json& b = j.at("base");
        if (b.is_string()) {
            std::ifstream bin(b.get<std::string>());
            if (!bin) throw std::runtime_error("cannot open base config: " + b.get<std::string>());
            base = nlohmann::json::parse(bin);
        } else {
            base = b;
        }
    }

    // parameter names and their value lists, in key order (json objects are sorted)
    std::vector<std::string> keys;
    std::vector<nlohmann::json> values;
    if (j.contains("parameters")) {
        for (const auto& item : j.at("parameters").items()) {
            if (!item.value().is_array() || item.value().empty()) {
                throw std::runtime_error("sweep parameter needs a non-empty list: " + item.key());
            }
            keys.push_back(item.key());
            values.push_back(item.value());
        }
    }

    // walk the cross product like an odometer; idx[k] picks a value for keys[k]
    std::vector<std::size_t> idx(keys.size(), 0);
    while (true) {
        nlohmann::json cfg = base;
        std::string label;
        for (std::size_t k = 0; k < keys.size(); ++k) {
            const nlohmann::json& v = values[k][idx[k]];
            set_key(cfg, keys[k], v);
            // e.g. "gpu.num_warps=4,l2.size_bytes=8192"
            if (k > 0) label += ",";
            label += keys[k] + "=" + v.dump();
        }
        SweepPoint p;
        p.label  = label;
        p.config = config_from_json(cfg);
        validate(p.config);
        spec.points.push_back(p);

        // bump the last key; when it rolls over, reset it and carry into the one before
        std::size_t k = keys.size();
        while (k > 0 && ++idx[k - 1] == values[k - 1].size()) {
            idx[k - 1] = 0;
            --k;
        }
        // every key rolled over, so every combination is done
        if (k == 0) break;
    }
    return spec;
}

std::vector<RunResult> run_sweep(const SweepSpec& spec, unsigned threads) {
    const std::size_t n = spec.points.size();
    std::vector<RunResult> results(n);
    if (n == 0) return results;
    // at least one worker, and never more workers than points
    const unsigned workers = static_cast<unsigned>(std::min<std::size_t>(std::max(threads, 1u), n));

    // next point index to hand out, shared by every worker
    std::atomic<std::size_t> next{0};
    // first error from any worker, rethrown after they all join
    std::exception_ptr error;
    std::mutex error_mutex;

    auto worker = [&]() {
        while (true) {
            // claim a point; fetch_add returns the old value, so no two workers share one
            const std::size_t i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= n) return;
            try {
                // each run owns its Simulator, so workers share nothing but `results`
                Simulator sim(spec.points[i].config);
                sim.load_program(spec.program);
                // slot i belongs only to point i, so no lock is needed
                results[i] = sim.run();
            } catch (...) {
                // an exception must not leave a std::thread; keep the first one
                std::lock_guard<std::mutex> lock(error_mutex);
                if (!error) error = std::current_exception();
            }
        }
    };

    std::vector<std::thread> pool;
    for (unsigned w = 0; w < workers; ++w)
        pool.emplace_back(worker);
    // wait for every worker before touching results
    for (std::thread& t : pool)
        t.join();

    if (error) std::rethrow_exception(error);
    return results;
}

void write_sweep_csv(const std::string& path, const SweepSpec& spec,
                     const std::vector<RunResult>& results) {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot write sweep csv: " + path);

    // header: label first, then every stats column
    std::vector<std::string> header = csv_header();
    header.insert(header.begin(), "label");
    write_line(out, header);

    // one row per point, in point order
    for (std::size_t i = 0; i < results.size(); ++i) {
        // divergence efficiency needs this point's lanes per warp
        std::vector<std::string> row = csv_row(results[i], spec.points[i].config.gpu.warp_size);
        // the label has commas in it, so quote it to keep it one field
        row.insert(row.begin(), "\"" + spec.points[i].label + "\"");
        write_line(out, row);
    }
}

std::vector<BenchRow> bench_sweep(const SweepSpec& spec,
                                  const std::vector<unsigned>& thread_counts) {
    std::vector<BenchRow> rows;
    // csv rows from the first run; every later run must match them exactly
    std::vector<std::vector<std::string>> reference;

    for (unsigned t : thread_counts) {
        // steady_clock never jumps like the wall clock can, so it is the one for timing
        const auto start                     = std::chrono::steady_clock::now();
        const std::vector<RunResult> results = run_sweep(spec, t);
        const auto stop                      = std::chrono::steady_clock::now();

        BenchRow row;
        row.threads = t;
        // duration<double> counts in seconds
        row.seconds = std::chrono::duration<double>(stop - start).count();
        rows.push_back(row);

        // this run as csv rows, the same text write_sweep_csv would write
        std::vector<std::vector<std::string>> csv;
        for (std::size_t i = 0; i < results.size(); ++i) {
            csv.push_back(csv_row(results[i], spec.points[i].config.gpu.warp_size));
        }
        // the first run is the reference; any later difference breaks determinism
        if (reference.empty()) {
            reference = csv;
        } else if (csv != reference) {
            throw std::runtime_error("sweep results differ with " + std::to_string(t) + " threads");
        }
    }
    return rows;
}

void write_bench_csv(const std::string& path, const std::vector<BenchRow>& rows) {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot write bench csv: " + path);

    out << "threads,seconds,speedup\n";
    // the first row is the 1-worker run, the baseline for speedup
    const double base = rows.empty() ? 0.0 : rows.front().seconds;
    out << std::fixed << std::setprecision(4);
    for (const BenchRow& r : rows) {
        // speedup = 1-worker time / this row's time
        const double speedup = r.seconds > 0.0 ? base / r.seconds : 0.0;
        out << r.threads << ',' << r.seconds << ',' << speedup << '\n';
    }
}

}  // namespace socsim
