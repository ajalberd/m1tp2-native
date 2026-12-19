// Compile separately. All generated battle/state files stay in a fresh scratch directory.
#include "../src/campaign_director.cpp"
#include "../src/deployment.h"
#include "../src/dynamic_campaign_state.h"
#include "../src/damage_model.h"
#include "../src/crew.h"
#include <cassert>
#include <filesystem>
#include <cstdarg>
namespace m1 {
bool InstallCallVerified(unsigned,unsigned,void*) { return false; }
WorldTheater WorldDynamicGetTheater() { return WorldTheater::Auto; }
void WorldDynamicSetTheater(WorldTheater) {}
void WorldDynamicBuildRoadSpurs(TerrainQuery) {}
void WorldDynamicPopulateLandmarks(bool,TerrainQuery) {}
void WorldInfraOnWorldLoaded(bool,TerrainQuery) {}
void FoliageWorldLoaded(bool,TerrainQuery) {}
Config g_cfg{};
FrameStats g_stats{};
CampaignSnapshot fixture{};
bool CampaignIsActive() { return true; }
void CampaignGetSnapshot(CampaignSnapshot& out) { out=fixture; }
bool VfsResolvePath(const std::string&,std::string&) { return false; }
void LogPrintf(const char* fmt,...) {
    va_list args;
    va_start(args,fmt);
    std::vprintf(fmt,args);
    va_end(args);
}
}

static void checkDeployment() {
    using namespace m1::deploy;
    assert(parse("1234")==15 && parse("124")==11 && parse("3")==4 && parse("41")==9);
    for (const char* bad:{"","0","5","112","12a"}) assert(!parse(bad));
    int o[4];
    assert(order(11,o)==3 && o[0]==0 && o[1]==1 && o[2]==3);
    assert(order(4,o)==1 && o[0]==2);
    assert(platoonFor(4)==0 && platoonFor(3)==79 && platoonFor(2)==79 && platoonFor(1)==104);
    assert(!validMask(0) && validMask(15) && !validMask(16));
    assert(validMask(parse("124")) && validMask(parse("1")) && !validMask(parse("234")) && !validMask(parse("4")));
    // Records of the tanks left behind come back byte for byte. Crew offsets match crew.h.
    static_assert(tankRecord(0)+0x14==m1::crew::offset(0,0) && tankRecord(3)+0x14==m1::crew::offset(3,0));
    uint8_t camp[0x520], original[0x520];
    for (int i=0;i<int(sizeof camp);++i) camp[i]=uint8_t(i*7);
    std::memcpy(original,camp,sizeof camp);
    Keep k;
    k.save(camp,0b1011);
    std::memset(camp+tankRecord(0),1,4*tankBytes); // native update touches all four
    assert(k.restore(camp)==1);
    assert(!std::memcmp(camp+tankRecord(2),original+tankRecord(2),tankBytes));
    assert(camp[tankRecord(0)]==1 && camp[tankRecord(3)+tankBytes-1]==1);
    auto a=absent(2);
    assert(a.status==1 && a.callsign==3 && !a.dead[0] && !a.dead[3]);
    // Rear repairs: hours accumulate across short battles instead of rounding away.
    m1::damage::Repairs r{0x314d4445,23,4,2,90};
    r.tank[1].damage(3,true);
    r.tank[1].damage(5,true);
    assert(r.tank[1].heat[2]==3);
    uint8_t carry=0;
    auto w=r.rested(1,95,carry);
    assert(w.heat[2]==3 && carry==5);
    r.tank[1]=w; r.rest[1]=carry; r.hours=95;
    w=r.rested(1,102,carry);
    assert(w.heat[2]==2 && carry==0);
    assert(r.matches(23,4,2,95));
    r.rest[0]=12;
    assert(!r.matches(23,4,2,95));
    static_assert(m1::damage::Repairs::legacySize()+4==sizeof(m1::damage::Repairs));
    // Tank swaps. Healthy platoon: nobody moves.
    int hull[4];
    int healthy[4]={0,0,0,0};
    assert(assignHulls(healthy,15,hull)==0 && hull[0]==0 && hull[3]==3);
    // Player's tank damaged, crew 3 stays behind: crew 1 takes tank 3, crew 3 keeps the damaged one.
    int lead[4]={4,0,0,0};
    assert(assignHulls(lead,parse("124"),hull)==1 && hull[0]==2 && hull[2]==0 && hull[1]==1 && hull[3]==3);
    // Everyone goes: the last wingman ends up with the damaged tank.
    assert(assignHulls(lead,15,hull)==1 && hull[0]==3 && hull[3]==0);
    // A deploying wingman with a damaged tank takes a staying crew's tank.
    int wing[4]={0,3,0,0};
    assert(assignHulls(wing,parse("12"),hull)==1 && hull[1]==3 && hull[3]==1 && hull[2]==2);
    // Least damaged tank goes to the player; staying crews give theirs up first.
    int mixed[4]={5,2,1,1};
    assert(assignHulls(mixed,parse("12"),hull)>=1 && hull[0]==3 && mixed[hull[1]]<=mixed[hull[2]] && mixed[hull[1]]==1);
    // Whatever happens, every tank still belongs to exactly one crew.
    for (unsigned m=1;m<16;m+=2) for (int a=0;a<4;a++) for (int b=0;b<4;b++) {
        int d[4]={a,b,(a+b)%4,3-a};
        assignHulls(d,m,hull);
        int seen=0;
        for (int c=0;c<4;c++) seen|=1<<hull[c];
        assert(seen==15);
        for (int c=1;c<4;c++) assert(d[hull[0]]<=d[hull[c]]);
    }
    std::printf("Deployment mapping, record keeping, tank swaps and rear repairs OK\n");
}

static void checkDynamicCampaign(const std::filesystem::path& work) {
    using namespace m1::dynamic;
    using m1::CampaignSnapshot;
    using m1::TheaterSlot;
    using m1::ReadTextFile;
    using m1::WriteTextFile;

    // Clock arithmetic and 6-hour strategic tick boundaries.
    StrategicClock c{};
    assert(c.day()==1 && c.hourOfDay()==0 && c.lastTick==0 && c.hoursToNextTick()==6);
    assert(c.advanceTo(5)==0 && c.totalHours()==5 && c.lastTick==0 && c.hoursToNextTick()==1);
    assert(c.advanceTo(6)==1 && c.lastTick==1 && c.totalTicks==1 && c.hoursToNextTick()==6);
    assert(c.advanceTo(20)==2 && c.lastTick==3 && c.totalTicks==3 && c.hourOfDay()==20 && c.day()==1);
    assert(c.advanceTo(20)==0 && c.totalTicks==3);
    // Regression: elapsed time cannot move backward inside advanceTo.
    assert(c.advanceTo(10)==0 && c.nativeHours==20 && c.lastTick==3);
    // Rest hours advance the strategic clock without touching nativeHours.
    assert(c.addRest(4)==1 && c.nativeHours==20 && c.restHours==4 && c.totalHours()==24);
    assert(c.day()==2 && c.hourOfDay()==0 && c.lastTick==4 && c.totalTicks==4);
    assert(c.addRest(12)==2 && c.lastTick==6 && c.totalTicks==6 && c.valid());

    // Store isolation by repairKey (two Poland Medium campaigns do not collide).
    auto makeSnap=[](uint32_t key,int w,int l,int h,int front=0) {
        CampaignSnapshot s{};
        s.valid=true; s.repairKey=key; s.theaterId=1; s.difficulty=1; s.serviceBranch=2;
        s.wins=w; s.losses=l; s.totalBattles=w+l; s.elapsedHours=h; s.playerFront=front;
        return s;
    };
    TheaterSlot ts{};
    ts.iadsStatus=2; ts.iadsTurns=3; ts.artyDisruptedTurns=2;
    ts.fuelDegradedTurns=1; ts.airbaseControlTurns=3; ts.reconIntelTurns=1; ts.lastDefenseBattle=4;
    auto thSum=StrategicTheaterSummary::from(ts);

    DynamicCampaignStore store{};
    DynamicCampaignTick tick{};
    auto* a=store.sync(makeSnap(0x11111111u,0,0,0),&thSum,&tick);
    assert(a && tick.created && tick.changed && tick.ticksElapsed==0 && a->clock.day()==1);
    assert(a->theater.iadsStatus==2 && a->theater.lastDefenseBattle==4);

    // Repeating the same snapshot does not mark dirty.
    store.sync(makeSnap(0x11111111u,0,0,0),&thSum,&tick);
    assert(tick.valid && !tick.created && !tick.reset && !tick.changed && tick.ticksElapsed==0);

    // Second campaign with identical theaterId/difficulty stays isolated.
    auto* b=store.sync(makeSnap(0x22222222u,2,1,15,1),nullptr,&tick);
    assert(b && b!=a && tick.created && b->clock.lastTick==2 && b->clock.totalTicks==2);
    assert(store.find(0x11111111u)->lastWins==0 && store.find(0x22222222u)->lastWins==2);

    // Advance campaign A across two ticks (0 -> 14h).
    a=store.sync(makeSnap(0x11111111u,1,0,14),&thSum,&tick);
    assert(tick.changed && tick.ticksElapsed==2 && tick.fromTick==0 && tick.toTick==2 && a->clock.totalTicks==2);

    // Rewound nativeHours triggers reset even if restHours had been added.
    a->clock.addRest(12);
    assert(a->clock.nativeHours==14 && a->clock.totalHours()==26);
    a=store.sync(makeSnap(0x11111111u,1,0,10),&thSum,&tick);
    assert(tick.reset && tick.changed && a->clock.restHours==0 && a->clock.nativeHours==10 && a->clock.lastTick==1);

    // Brand-new campaign with same key resets previous progress.
    a=store.sync(makeSnap(0x11111111u,0,0,0),nullptr,&tick);
    assert(tick.reset && a->lastBattles==0 && a->clock.lastTick==0);

    // Save + reload roundtrip and corruption rejection.
    auto path=(work/DynamicCampaignStore::kFileName).string();
    assert(store.save(path.c_str()));
    DynamicCampaignStore loaded{};
    assert(loaded.load(path.c_str()));
    assert(loaded.find(0x11111111u) && loaded.find(0x22222222u));
    assert(loaded.find(0x22222222u)->lastWins==2 && loaded.find(0x22222222u)->clock.lastTick==2);

    auto raw=ReadTextFile(path);
    assert(raw.size()==sizeof(DynamicCampaignStore));
    std::string badMagic=raw; badMagic[0]^=1;
    assert(WriteTextFile(path+".bad",badMagic) && !loaded.load((path+".bad").c_str()));
    std::string badVer=raw; badVer[4]=99;
    assert(WriteTextFile(path+".bad",badVer) && !loaded.load((path+".bad").c_str()));
    assert(WriteTextFile(path+".bad",raw.substr(0,raw.size()-1)) && !loaded.load((path+".bad").c_str()));
    assert(WriteTextFile(path+".bad",raw+"x") && !loaded.load((path+".bad").c_str()));
    DynamicCampaignStore badSlot=loaded;
    badSlot.slots[0].clock.lastTick=999;
    assert(!badSlot.validStore());

    // LRU eviction: filling past 8 slots evicts the least-recently-used key.
    DynamicCampaignStore full{};
    for (uint32_t i=1;i<=8;++i) assert(full.sync(makeSnap(0xA000u+i,0,0,int(i)),nullptr));
    // Touch key 1 so key 2 becomes oldest.
    full.sync(makeSnap(0xA001u,1,0,12),nullptr);
    assert(full.sync(makeSnap(0xA009u,0,0,1),nullptr));
    assert(full.find(0xA001u) && !full.find(0xA002u) && full.find(0xA009u));

    // Invalid snapshots rejected cleanly.
    assert(!full.sync(makeSnap(0,0,0,0)));
    CampaignSnapshot badSnap=makeSnap(0xBEEFu,0,0,-5);
    assert(!full.sync(badSnap));

    // Verify linkPlatoon latent fix concept: rested() advances wear before ranking hulls.
    m1::damage::Repairs rep{0x314d4445,0x11111111u,1,0,10};
    rep.tank[0].damage(0,false); // 1 step (12 h to clear)
    rep.rest[0]=6;               // already 6 h toward repair
    uint8_t carry=0;
    auto ready=rep.rested(0,16,carry);
    assert(!ready.pending() && carry==0);

    std::printf("Dynamic campaign save, clock, isolation, LRU and corruption checks OK\n");
}

int main(int argc,char** argv) {
    using namespace m1;
    namespace fs=std::filesystem;
    // The optional argument is a read-only game directory for a real Poland fixture.
    fs::path game=argc>1 ? fs::absolute(argv[1]) : fs::path{};
    fs::path work=fs::absolute("director-"+std::to_string(GetCurrentProcessId()));
    assert(fs::create_directory(work));
    fs::current_path(work);
    g_gameRootCached=work.string();  // the director keeps its files in the game folder
    fs::create_directory("Game");
    std::printf("Fixtures %s\n",work.string().c_str());
    std::string source="BATTLEFIELD: poland 576 586 0 12 1 1\r\n"
        "ENGAGEMENT: BLUE MISSION_BLUE_CONTACT 0 0 211\r\nENGAGEMENT: RED MISSION_RED_DEFEND_POS 0 0 31\r\n"
        "OBJECTIVE: RED OBJECTIVE_TWOKRADIUS 555 540\r\nRUNAI: RED\r\nSIDE: 0\r\nMACHINE: 1\r\n"
        "PLATOON: 0 558 556 329 0 558 556 2 2\r\nORDER_MODE_WAYPT:\r\n"
        "PLATOON: 15 562 553 329 0 562 553 2 8\r\nORDER_MODE_WAYPT:\r\n"
        "PLATOON: 44 586 588 329 0 576 586 2 0\r\nLOGIC: LOGIC_OUTPOST\r\n"
        "ORDER_HALT:\r\nADDWAYPT: 550 550\r\n";
    for (int i=0;i<7;++i) source+="PLATOON: 35 587 605 329 0 576 586 2 0\r\nLOGIC: LOGIC_MAIN_DEFENSE\r\n";
    source+="START: 250 220\r\n";
    if (!game.empty()) {
        fs::create_directories("World/poland");
        for (auto name:{"terrain.dat","objects.txt"})
            fs::copy_file(game/"World/poland"/name,fs::path("World/poland")/name);
        auto battle=ReadTextFile((game/"Game/battle.txt").string());
        if (battle.find("BATTLEFIELD: poland ")!=std::string::npos) source=battle;
    }
    assert(WriteTextFile("Game/battle.txt",source));

    // Save one v1 record in every slot. Check alignment, migration, reload and rewind.
    TheaterStateStore state{};
    state.version=1;
    std::string legacy(reinterpret_cast<char*>(&state),8);
    int k=0;
    for (auto& s:state.slots) {
        s.ResetForCampaign(++k,1,8,0,56);
        s.iadsTurns=k;
        s.iadsStatus=IADS_SUPPRESSED;
        s.MarkSiteCleared(550,555,6,4);
        legacy.append(reinterpret_cast<char*>(&s),404);
    }
    assert(legacy.size()==3240 && WriteTextFile(TheaterFile(),legacy));
    TheaterStateStore check{};
    assert(check.Load(TheaterFile().c_str()));
    for (int i=0;i<8;++i) {
        auto& s=check.slots[i];
        assert(s.lastDefenseBattle==0 && s.iadsTurns==i+1 && s.IsSiteCleared(550,555,6));
    }
    fixture.valid=true;
    fixture.theaterId=fixture.difficulty=1;
    fixture.wins=fixture.totalBattles=8;
    fixture.elapsedHours=56;
    CampaignSnapshot sim=fixture;
    auto& slot=check.SyncForCampaign(sim);
    for (int i=0;i<5;++i) {
        sim.totalBattles=i;
        assert(bool(slot.DefenseReason(sim,false,false))==(i>=4));
        assert(bool(slot.DefenseReason(sim,false,true))==(i>=2));
        assert(slot.DefenseReason(sim,true,false));
    }
    sim.totalBattles=3;
    sim.fronts[0].active=true;
    sim.fronts[0].lastDelta=-1;
    assert(slot.DefenseReason(sim,false,false));
    slot.fuelDegradedTurns=1;
    assert(!slot.DefenseReason(sim,false,true));
    slot.fuelDegradedTurns=0;
    sim.flankEventActive=sim.flankEventIsPullback=true;
    sim.totalBattles=2;
    assert(slot.DefenseReason(sim,false,false));

    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    assert(PrepareBoardLocked("Game/battle.txt","."));
    assert(g_board.isDefense && g_board.offerCount==3 && g_board.selectedIdx==2);
    for (int i=0;i<3;++i) {
        CampaignDirectorSelectOffer(i);
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        auto text=ReadTextFile(g_cachedRedirect);
        assert(WriteTextFile("op"+std::to_string(i)+".txt",text));
        auto has=[&](const std::string& key){return text.find(key)!=std::string::npos;};
        auto grid=std::to_string(g_activeOp.objGridX)+" "+std::to_string(g_activeOp.objGridZ);
        assert(has("OBJECTIVE: BLUE OBJECTIVE_ONEKRADIUS "+grid));
        if (i==1) {
            assert(has("MISSION_BLUE_DELIBERATE") && !has("OBJECTIVE: RED"));
        } else {
            assert(has(i==0?"MISSION_BLUE_DEFEND_SECTOR":"MISSION_BLUE_DEFEND_POS"));
            assert(has("MISSION_RED_BREAKTHRU") && has("OBJECTIVE: RED OBJECTIVE_ONEKRADIUS "+grid));
            assert(!has("LOGIC_MAIN_DEFENSE") && !has("ADDWAYPT: 550 550"));
            assert(has("LOGIC_MECH_ASSAULT") || has("LOGIC_TANK_ASSAULT"));
        }
    }
    LeaveCriticalSection(&g_dirLock);
    fixture.totalBattles=++fixture.wins;
    assert(CampaignDirectorOnBattleFinished(true,false)==1);
    assert(check.Load(TheaterFile().c_str()) && check.slots[0].lastDefenseBattle==9);
    assert(!check.slots[0].DefenseReason(fixture,false,true));
    fixture.totalBattles=fixture.wins=3;
    assert(check.SyncForCampaign(fixture).lastDefenseBattle==0);
    // Check attack droughts and the effect of deliberately disrupting reserves.
    for (int profile=0;profile<4;++profile) {
        TheaterSlot ts{};
        CampaignSnapshot s{};
        s.valid=s.fronts[0].active=true;
        s.fronts[0].lastDelta=profile==1 ? -1 : 0;
        int defenses=0;
        for (int battle=0;battle<60;++battle) {
            s.totalBattles=battle;
            ts.artyDisruptedTurns=profile==3;
            bool defense=ts.DefenseReason(s,false,profile>=2)!=nullptr;
            assert(battle-ts.lastDefenseBattle<=4);
            if (defense) {
                assert(battle-ts.lastDefenseBattle>=2);
                ts.lastDefenseBattle=battle+1;
                ++defenses;
            }
        }
        int expected[]={12,15,20,12};
        assert(defenses==expected[profile]);
    }
    // All service/theater preset combinations must be affordable and available.
    int tested=0;
    for (auto world:{"poland","mold","iraq","egypt","ntc"})
    for (int service:{1,2,3}) for (int kind:{1,4,5,6,8,9}) {
        if (kind==5 && !IsEuroOrGulfWorld(world)) continue;
        g_board.serviceBranch=service;
        std::snprintf(g_board.world,sizeof g_board.world,"%s",world);
        auto& offer=g_board.offers[g_board.selectedIdx];
        offer.opKind=kind;
        offer.difficulty=kind>=8 ? OP_DIFF_EASY : kind==1 ? OP_DIFF_MEDIUM : OP_DIFF_HARD;
        RequisitionUnit list[20];
        int n=CampaignDirectorGetRequisitionCatalog(service,world,kind==5,list,20);
        for (int preset:{0,1,2}) {
            ApplyRequisitionPresetLocked(preset);
            int spent=0;
            assert(g_board.reqCount>=1 && g_board.reqCount<=3);
            for (int i=0;i<g_board.reqCount;++i) {
                int pid=g_board.reqPids[i];
                auto unit=std::find_if(list,list+n,[&](auto& u){return u.pid==pid;});
                assert(unit!=list+n);
                spent+=unit->cost;
            }
            assert(spent==g_board.reqSpent && spent<=g_board.reqBudget);
            ++tested;
        }
    }
    std::printf("Campaign director checks passed including %d presets\n",tested);
    checkDeployment();
    checkDynamicCampaign(work);
}
