// Standalone strategic campaign runner. Reads snapshots but never writes saves.
#define NOMINMAX
#include "campaign_simulation.h"
#include <charconv>
#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <stdexcept>
#include <vector>

using namespace m1::dynamic;
using std::string;

static constexpr auto help = R"(Campaign simulator   |   default: Poland, medium, 10 days, seed 1
  --save FILE [--key HEX]   Simulate a copy of the most recently used or specified commander
  --theater poland|iraq           Fresh campaigns only (default: poland)
  --difficulty easy|medium|hard   Fresh campaigns only
  --strategy urgent|rotate|push   Earliest deadline, rotate fronts, or stay on one front
  --seed N --runs N --days N      Repeat with consecutive seeds, two operations per day
  --orders FILE                   Execute a script instead of automatic days
  --lodz                          Replay the 20-loss Lodz Ridge regression case
  --trace                         Print CSV per operation instead of per campaign

Script lines (fronts 0..3, hours 1..24, # comments):
  rest HOURS
  auto FRONT HOURS
  win|loss FRONT HOURS REGIMENT_KILLS ATTACHED_KILLS PLAYER_TANKS_LOST [bonus]
)";

static uint32_t number(string token, uint32_t lo, uint32_t hi, int base = 10) {
    uint32_t n = 0;
    if (base == 16 && token.starts_with("0x")) token.erase(0, 2);
    const char* end = token.data() + token.size();
    auto parsed = std::from_chars(token.data(), end, n, base);
    if (parsed.ec != std::errc{} || parsed.ptr != end || n < lo || n > hi)
        throw std::runtime_error("Invalid number: " + token);
    return n;
}

static std::vector<SimOrder> parseOrders(const string& file) {
    std::ifstream input(file);
    if (!input) throw std::runtime_error("Cannot open " + file);
    std::vector<SimOrder> orders;
    string line;
    int row = 0;
    while (std::getline(input, line)) {
        ++row;
        std::istringstream words(line.substr(0, line.find('#')));
        string cmd, extra;
        if (!(words >> cmd)) continue;
        SimOrder order{};
        auto field = [&](int low, int high) {
            string token;
            words >> token;
            return int(number(token, low, high));
        };
        order.rest = cmd == "rest";
        if (!order.rest) order.front = field(0, 3);
        order.hours = field(1, 24);
        if (cmd == "win" || cmd == "loss") {
            order.win = cmd == "win";
            order.rosterKills = field(0, 28);
            order.attachedKills = field(0, 255);
            order.blueKills = field(0, 4);
        } else if (cmd != "auto" && !order.rest) throw std::runtime_error("Unknown order: " + cmd);
        if (words >> extra) {
            if (cmd != "win" || extra != "bonus" || (words >> extra))
                throw std::runtime_error("Unexpected field on line " + std::to_string(row));
            order.bonus = true;
        }
        orders.push_back(order);
    }
    if (orders.empty() || input.bad()) throw std::runtime_error("Empty or unreadable orders file");
    return orders;
}

static const char* outcome(TheaterOutcome end) {
    return end == TheaterOutcome::NatoVictory ? "NATO" :
           end == TheaterOutcome::OpforVictory ? "OPFOR" : "ongoing";
}

int main(int argc, char** argv) try {
    int runs = 1, days = 10, difficulty = 1, theater = 1;
    uint32_t seed = 1, key = 0;
    Strategy strategy = Strategy::Urgent;
    bool trace = false, lodz = false, setDays = false, setDifficulty = false, setTheater = false;
    string path, script;
    for (int i = 1; i < argc; ++i) {
        string arg = argv[i];
        auto value = [&]() -> string {
            if (++i == argc) throw std::runtime_error("Missing value after " + arg);
            return argv[i];
        };
        if (arg == "--help" || arg == "-h") { std::cout << help; return 0; }
        else if (arg == "--runs") runs = number(value(), 1, 100000);
        else if (arg == "--days") { setDays = true; days = number(value(), 1, 1000); }
        else if (arg == "--seed") seed = number(value(), 1, UINT32_MAX);
        else if (arg == "--save") path = value();
        else if (arg == "--key") key = number(value(), 1, UINT32_MAX, 16);
        else if (arg == "--trace") trace = true;
        else if (arg == "--lodz") lodz = true;
        else if (arg == "--orders") script = value();
        else if (arg == "--strategy") {
            string v = value();
            if (v == "urgent") strategy = Strategy::Urgent;
            else if (v == "rotate") strategy = Strategy::Rotate;
            else if (v == "push") strategy = Strategy::Push;
            else throw std::runtime_error("Unknown strategy: " + v);
        } else if (arg == "--theater") {
            setTheater = true;
            string v = value();
            if (v == "poland") theater = 1;
            else if (v == "iraq") theater = 4;
            else throw std::runtime_error("Unknown theater: " + v);
        } else if (arg == "--difficulty") {
            setDifficulty = true;
            string v = value();
            if (v == "hard") difficulty = 0;
            else if (v == "medium") difficulty = 1;
            else if (v == "easy") difficulty = 2;
            else throw std::runtime_error("Unknown difficulty: " + v);
        } else throw std::runtime_error("Unknown option: " + arg);
    }
    if ((key && path.empty()) || ((setDifficulty || setTheater) && !path.empty()) || (setDays && !script.empty()) ||
        (lodz && (setDays || !script.empty() || !path.empty() || setDifficulty || setTheater)) ||
        seed > UINT32_MAX - uint32_t(runs - 1)) throw std::runtime_error("Incompatible options or seed overflow");

    DynamicCampaignStore store{};
    const DynamicCampaignSlot* initial = nullptr;
    if (!path.empty()) {
        if (!store.load(path.c_str())) throw std::runtime_error("Cannot load campaign: " + path);
        for (auto& s : store.slots)
            if (s.valid && (!key || key == s.campaignKey) && (!initial || s.lastUsedSeq > initial->lastUsedSeq))
                initial = &s;
        if (!initial) throw std::runtime_error("Commander unavailable");
        std::cerr << "Read-only snapshot " << std::hex << initial->campaignKey << std::dec
                  << ", day " << initial->clock.day() << ", " << initial->lastWins << "W/"
                  << initial->lastLosses << "L\n";
    }
    std::vector<SimOrder> orders;
    if (lodz) orders.push_back({2, 6, false, 1, 11, 9, 2, false});
    else if (!script.empty()) orders = parseOrders(script);
    else orders.resize(days * 2);
    std::cout << (trace ?
        "seed,step,hour,front,operation,formation,result,red_deployed,red_ground_kills,red_roster_losses,red_remaining,blue_roster_losses,control_before,control_after,flight,offscreen,expired,cp,salvage,outcome\n" :
        "seed,battles,wins,losses,outcome,nato_sectors,opfor_sectors,contested,nato_vehicles,opfor_vehicles,red_ground_kills,red_roster_losses,blue_roster_losses,flights,offscreen,expired,idle,cp,salvage\n");
    for (int run = 0; run < runs; ++run, ++seed) {
        CampaignSimulation sim{};
        if (initial) sim.start(*initial, seed);
        else if (lodz) sim.lodz(seed);
        else sim.fresh(theater, difficulty, seed);
        const auto& s = sim.state;
        const auto& res = sim.result;
        int i = 0;
        for (auto& order : orders) {
            if (res.outcome != TheaterOutcome::Ongoing) break;
            ++i;
            SimStep step{};
            if (!sim.advance(order, strategy, step))
                throw std::runtime_error("Seed " + std::to_string(seed) + ", order " + std::to_string(i) +
                    " failed. Check front availability, deployed strength and campaign limits.");
            auto& r = step.report;
            if (lodz && (step.deployed != 11 || r.redLosses != 11 || r.redAlive != 2 || r.flipped))
                throw std::runtime_error("Lodz regression failed");
            if (trace) std::cout << seed << ',' << i << ',' << s.clock.totalHours() << ','
                << (r.hasBattle ? int(r.front) : -1) << ',' << std::quoted(r.hasBattle ? r.title : "Rest", '"', '"')
                << ',' << std::quoted(r.redName, '"', '"') << ',' << (r.hasBattle ? (r.won ? "win" : "loss") : "-")
                << ',' << step.deployed << ',' << r.redBattleLosses << ',' << r.redLosses << ',' << r.redAlive
                << ',' << r.blueLosses << ',' << r.ctrlBefore << ',' << r.ctrlAfter << ',' << step.flight.name()
                << ',' << step.offscreen << ',' << step.expired << ',' << s.economy.commandPoints
                << ',' << s.economy.salvage << ',' << outcome(res.outcome) << '\n';
        }
        if (!trace) std::cout << seed << ',' << res.battles << ',' << res.wins << ',' << res.battles - res.wins
            << ',' << outcome(res.outcome) << ',' << res.blueSectors << ',' << res.redSectors << ',' << res.contested
            << ',' << res.blueVehicles << ',' << res.redVehicles << ',' << res.redTotal << ',' << res.redRoster
            << ',' << res.blueRoster << ',' << res.flights << ',' << res.offscreen << ',' << res.expired
            << ',' << res.idle << ',' << s.economy.commandPoints << ',' << s.economy.salvage << '\n';
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << "campaign_sim: " << e.what() << "\nUse --help for usage.\n";
    return 1;
}
