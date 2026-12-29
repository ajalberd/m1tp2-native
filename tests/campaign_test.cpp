// Compile separately. All generated battle/state files stay in a fresh scratch directory.
#include <set>
#include "../src/crew_loss.h"
#include "../src/combat_ai.h"
#include "../src/evasion.h"
#include "../src/gunship.h"
#include "../src/threat.h"
#include "../src/campaign_director.cpp"
#include "../src/deployment.h"
#include "../src/bunker.h"
#include "../src/tc_gun.h"
#include "../src/action_cam.h"
#include "../src/bailout.h"
#include "../src/smoke.h"
#include "../src/crewman.h"
#include "../src/coop_field.h"
#include "../src/net_lan_proto.h"
#include "../src/dynamic_campaign_state.h"
#include "../src/campaign_simulation.h"
#include "../src/campaign_ui.h"
#include "../src/damage_model.h"
#include "../src/crew.h"
#include "../src/vehicle_shape.h"
#include "../src/loadout.h"
#include "../src/combat_ai.h"
#include "../src/helicopter.h"
#include "../src/settings.h"
#include "../src/launcher_update.h"
#include "../src/launcher_data.h"
#include "../src/realistic_sight.h"
#include "../src/vehicle_driving.h"
#include "../src/gunnery.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <memory>
#include <cstdarg>
namespace m1::dynamic {
int enemyPlatoons=0;
ActiveMission chosen{};
int planEnemyPlatoons(int,int most,int* pids,int* counts,char*,size_t,int) {
    int n=std::min(most,enemyPlatoons);
    for (int i=0;i<n;++i) { pids[i]=i%2 ? 45 : 39; counts[i]=4; }
    return n;
}
bool activeMission(ActiveMission& out) { out=chosen; return chosen.valid; }
bool corridorProgress(int[4]) { return false; }
bool current(DynamicCampaignSlot&) { return false; }
}
namespace m1 {
bool InstallCallVerified(unsigned,unsigned,void*) { return false; }
WorldTheater WorldDynamicGetTheater() { return WorldTheater::Auto; }
void WorldDynamicSetTheater(WorldTheater) {}
void WorldDynamicBuildRoadSpurs(TerrainQuery) {}
void WorldDynamicPopulateLandmarks(bool,TerrainQuery) {}
void WorldInfraOnWorldLoaded(bool,TerrainQuery) {}
namespace campaign_worker { bool orders() { return false; } bool wanted() { return false; } }
namespace installations { void beginWorld() {} void endWorld() {} const Site* place(Kind,float,float,int) { return nullptr; } }
void FoliageWorldLoaded(bool,TerrainQuery) {}
static bool lan = false;
bool NetLanSessionActive() { return lan; }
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

// Every campaign battle has to be laid out along the real front, with nothing behind the player.
static void checkBattlefieldLayout() {
    using namespace m1;
    using dynamic::chosen;
    const auto mode=g_cfg.campaignMode;
    g_cfg.campaignMode=CAMPAIGN_DYNAMIC;
    dynamic::enemyPlatoons=6;
    int bearings=0;
    // Places in every direction, so each attack finds its extra objectives.
    const auto places=std::filesystem::path("World")/g_parsed.world;
    std::filesystem::create_directories(places);
    {
        std::ofstream marks(places/"landmarks.txt");
        static constexpr const char* kinds[]={"depot","industrial","airbase","town"};
        for (int i=0;i<12;++i) marks << "1|" << kinds[i%4] << '|' << 700+std::lround(25*std::cos(i*.5236)) << '|'
                                     << 900+std::lround(25*std::sin(i*.5236)) << "|Place " << i << "|Test\n";
    }
    double last=99;
    for (int turn=0;turn<16;++turn) for (int hold=0;hold<2;++hold) for (int fort=0;fort<4;fort+=3) {
        const double a=turn*.3926991;
        chosen={};
        chosen.valid=true;
        chosen.gx=700; chosen.gz=900;
        chosen.axisX=int16_t(std::lround(200*std::cos(a)));
        chosen.axisZ=int16_t(std::lround(200*std::sin(a)));
        chosen.opKind=hold ? 2 : 0;
        chosen.fortified=uint8_t(fort);
        std::snprintf(chosen.sectorName,sizeof chosen.sectorName,"Testville");
        const auto sel=g_board.offers[g_board.selectedIdx];
        const auto aimed=AimBattle(g_parsed,sel,&chosen,".");
        BattleLayoutPreview L{};
        assert(ComputeBattleLayout(aimed,sel,g_board.isDefense,&chosen,".",L));
        const double bx=L.blueGridX-L.objGridX,bz=L.blueGridZ-L.objGridZ,distance=std::hypot(bx,bz);
        assert(L.objGridX==700 && L.objGridZ==900);
        const bool holding=L.defending;
        const double off=std::acos(std::clamp((bx*std::cos(a)+bz*std::sin(a))/distance,-1.,1.));
        assert(off<.95);                               // on the side the attack really comes from
        assert(holding ? distance<=9.5 : distance>=30 && distance<=44);
        const double h=L.blueHdgDeg/57.29577951,fx=-std::sin(h),fz=-std::cos(h);
        assert((holding ? 1 : -1)*(fx*bx+fz*bz)>0);     // facing the enemy or the objective
        if (!holding && std::abs(std::atan2(bz,bx)-last)>.2) ++bearings;
        if (!holding) last=std::atan2(bz,bx);
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        const auto text=ReadTextFile(g_cachedRedirect);
        const auto objective="OBJECTIVE: BLUE OBJECTIVE_ONEKRADIUS 700 900";
        assert(text.find(objective)!=std::string::npos);
        if (holding) assert(text.find("OBJECTIVE: RED OBJECTIVE_ONEKRADIUS 700 900")!=std::string::npos);
        // Every attack has two objectives, a hard one three, and a hold a place ahead of the line.
        // The battle file holds a garrison for each site.
        const auto& goals=L.goals;
        const bool hard=sel.difficulty==OP_DIFF_HARD;
        assert(goals.hold==(holding && goals.count) && (!holding || goals.count==2*L.line.dugCount));
        if (!holding) assert(goals.count==(L.effectiveOpKind==8 ? 0 : hard ? 3 : 2));
        assert(objectives::planned.count==goals.count);
        if (goals.count && !holding) {
            assert(goals.goals[goals.main()].gx==700 && goals.goals[goals.main()].gz==900);
            assert((goals.goals[0].kind==objectives::Kind::Bunkers)==(hard && L.line.count>0));
            int site=0;
            for (int i=0;i<goals.count;++i) if (goals.goals[i].kind==objectives::Kind::Site) {
                const auto& g=goals.goals[i];
                assert(i>goals.main() && std::max(std::abs(g.gx-L.bfGridX),std::abs(g.gz-L.bfGridZ))<=40);
                assert(std::hypot(g.gx-700,g.gz-900)>=19 && std::hypot(g.gx-L.blueGridX,g.gz-L.blueGridZ)>=24);
                int garrison=0;
                for (size_t at=0;(at=text.find("PLATOON: ",at))!=std::string::npos;++at) {
                    int pid,x,z,h,f,tx,tz,skill,slot;
                    std::sscanf(text.c_str()+at,"PLATOON: %d %d %d %d %d %d %d %d %d",&pid,&x,&z,&h,&f,&tx,&tz,&skill,&slot);
                    const int first=objectives::callsign+objectives::perSite*site;
                    if (slot<first || slot>=first+objectives::perSite) continue;
                    const double away=std::hypot(x-g.gx,z-g.gz);
                    assert(slot==first+2 ? away>objectives::radius : away<objectives::radius);
                    garrison+=slot<first+2;
                }
                assert(garrison>=1);
                ++site;
            }
            assert(site==goals.sites() && site>=1);
        }
        int red=0,dug=0,player=0,flanking=0,extra=0;
        for (size_t at=0;(at=text.find("PLATOON: ",at))!=std::string::npos;++at) {
            int pid,x,z,heading,form,tx,tz,skill,slot;
            assert(std::sscanf(text.c_str()+at,"PLATOON: %d %d %d %d %d %d %d %d %d",&pid,&x,&z,&heading,&form,&tx,&tz,&skill,&slot)==9);
            const double ahead=(x-L.blueGridX)*fx+(z-L.blueGridZ)*fz;
            if (pid==0) {
                assert(x==L.blueGridX && z==L.blueGridZ && heading==L.blueHdgDeg);
                ++player;
            } else if (!IsBluePlatoonId(pid)) {
                assert(ahead>(holding ? slot>=objectives::callsign || pid==98 ? 0 : 14 : 5));
                assert(slot>=objectives::callsign || heading!=L.blueHdgDeg);
                ++red;
                const double across=std::abs((x-L.blueGridX)*fz-(z-L.blueGridZ)*fx);
                flanking+=slot<=19 && pid>=35 && pid<=60 && across>ahead*.7;
                extra+=slot>=16 && slot<=19;
                const auto next=text.find('\n',at)+1;
                dug+=slot<3 && x==tx && z==tz && text.compare(next,26,"LOGIC: LOGIC_MAIN_DEFENSE\r")==0;
            }
        }
        assert(player==1 && red>=4);
        if (!holding) assert(dug==fort);
        // A hold on Medium and up brings more platoons, one round a flank, and guns.
        const auto& guns=strongpoint::planned.guns;
        if (holding && sel.difficulty>=OP_DIFF_MEDIUM) {
            assert(extra>=2 && flanking>=1);
            assert(strongpoint::planned.assault && guns.missions==strongpoint::barrage(sel.difficulty,false).missions);
            assert(std::abs(guns.x-L.blueGridX*100.f)<1 && guns.fx*fx+guns.fz*fz>.9);
        } else assert(!strongpoint::planned.assault && !guns.missions);
        // Support bought with CP reaches the battle file, and only when bought.
        auto count=[](const std::string& s,const char* what) {
            int n=0;
            for (size_t at=0;(at=s.find(what,at))!=std::string::npos;++at) ++n;
            return n;
        };
        auto nato=[&](const std::string& s) { return count(s,"SUPPORT: 17 ")+count(s,"SUPPORT: 18 ")+count(s,"SUPPORT: 19 ")+
            count(s,"SUPPORT: 21 ")+count(s,"SUPPORT: 22 ")+count(s,"SUPPORT: 23 ")+count(s,"SUPPORT: 24 ")+count(s,"SUPPORT: 89 ")+count(s,"SUPPORT: 90 "); };
        assert(!strongpoint::planned.prep.missions);
        g_board.support=dynamic::spending::Barrage|dynamic::spending::AirCover;
        chosen.intel=100;
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        const auto bought=ReadTextFile(g_cachedRedirect);
        assert(strongpoint::planned.prep.missions>0 && !g_activeFlight.pid);
        const bool sold=dynamic::spending::sellsSupport(sel.difficulty,false);
        assert(nato(bought)==nato(text)+(g_board.coverAdds(sel,sold)!=0));
        {   // From Medium the mortars and one 155 mm battery are free. Helicopters and rockets come only when bought.
            const auto stock=[&](bool on) {
                const auto keep=g_parsed;
                for (const char* l : {"SUPPORT: 17 550 550 0 0 560 560 2 6","SUPPORT: 106 0 0 0 0 0 0 2 3","SUPPORT: 84 0 0 0 0 0 0 2 9",
                                      "SUPPORT: 86 0 0 0 0 0 0 2 5","SUPPORT: 85 0 0 0 0 0 0 2 2","SUPPORT: 87 0 0 0 0 0 0 2 4"}) g_parsed.lines.push_back(l);
                g_parsed.hasBlueArty=g_parsed.hasBlueHeli=g_parsed.hasBlueRockets=true;
                g_board.support=on ? dynamic::spending::AirCover|dynamic::spending::Rockets : 0;
                assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
                g_parsed=keep;
                return ReadTextFile(g_cachedRedirect);
            };
            const auto plain=stock(false);
            const std::string note=g_activeOp.supportNote;
            const auto paid=stock(true);
            assert(count(plain,"SUPPORT: 84 ")==1 && count(plain,"SUPPORT: 106 ")==1);
            if (sold) {
                assert(!count(plain,"SUPPORT: 17 ") && !count(plain,"SUPPORT: 87 ") && count(plain,"SUPPORT: 85 ")+count(plain,"SUPPORT: 86 ")==1);
                assert(count(paid,"SUPPORT: 87 ")==1 && nato(paid)==nato(plain)+(g_board.coverAdds(sel,true)==1));
                assert(note.find("rocket")==std::string::npos && std::strstr(g_activeOp.supportNote,"rocket launchers"));
                assert(std::string(CampaignDirectorBuildOpsOrdersText("")).find("rocket launchers")!=std::string::npos);
            } else assert(count(plain,"SUPPORT: 87 ")==1 && count(plain,"SUPPORT: 85 ")==1 && count(paid,"SUPPORT: 87 ")==1);
        }
        assert(count(bought,"SUPPORT: 91 ")+count(bought,"SUPPORT: 20 ")>=1);
        g_board.support=0;
        // The final battle always has guns, and helicopters even while the SAMs are up.
        auto guns155=[&](const std::string& s) { return count(s,"SUPPORT: 85 ")+count(s,"SUPPORT: 86 ")+count(s,"SUPPORT: 87 "); };
        chosen.finale=true;
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        const auto last=ReadTextFile(g_cachedRedirect);
        assert(guns155(last)==1);
        if (hard && g_board.offers[g_board.selectedIdx].airPolicy==AIR_POLICY_DENIED) {
            assert(!nato(text) && nato(last)==1 && !count(last,"SUPPORT: 89 "));
            assert(std::strstr(g_activeOp.supportNote,"helicopters"));
        }
        // Howitzers the mission already has are not doubled.
        const bool had=g_parsed.hasBlueArty;
        g_parsed.hasBlueArty=true;
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        assert(!guns155(ReadTextFile(g_cachedRedirect)));
        g_parsed.hasBlueArty=had;
    }
    assert(bearings>=10);

    // Broken strongpoints weaken the sector whether or not the battle was won.
    auto slot=std::make_unique<dynamic::DynamicCampaignSlot>();
    slot->ensureWorld();
    auto& sector=slot->sectors[2];
    sector.fortified=2;
    dynamic::ActiveMission op{};
    op.valid=true; op.sectorIdx=2;
    dynamic::BattleResult battle{};
    battle.strongpoints=1;
    const auto result=dynamic::resolveOperation(*slot,op,battle);
    assert(result.report.fortBefore==2 && result.report.fortAfter==1 && sector.fortified==1);

    // The main objective wins. An extra site adds ground and CP even when the platoon dies there.
    {
        using namespace objectives;
        Request r;
        r.blueX=100; r.blueZ=140; r.objX=100; r.objZ=100; r.boxX=100; r.boxZ=110; r.mainName="Town";
        const std::vector<Candidate> sites{{Sam,125,95,"Battery"},{Village,100,75,"Hamlet"},{Sam,100,20,"Too far"},{Depot,100,118,"Too near"}};
        auto p=objectives::plan(r,sites);
        assert(p.count==2 && p.main()==0 && p.goals[1].type==Sam && !std::strcmp(p.goals[1].name,"Battery"));
        r.avoid=1u<<Sam;
        assert(objectives::plan(r,sites).goals[1].type!=Sam);
        // The only place in reach shares its vehicles with the main targets, so other troops hold it.
        p=objectives::plan(r,{sites[0]});
        assert(p.count==2 && p.goals[1].type==Sam && p.goals[1].plain);
        r.avoid=0; r.bunkers=true; r.bunkerX=100; r.bunkerZ=120;
        p=objectives::plan(r,sites);
        assert(p.count==3 && p.goals[0].kind==Kind::Bunkers && p.main()==1 && p.goals[2].kind==Kind::Site);
        r.bunkers=false; r.extras=2;
        p=objectives::plan(r,sites);
        assert(p.count==3 && p.goals[1].type==Sam && p.goals[2].type!=Sam);
        assert(!objectives::plan(r,{}).count); // no place on the map in reach: the stock battle
        assert(!std::strcmp(compass(1,-1),"NE") && !std::strcmp(compass(0,1),"S") && !std::strcmp(compass(-1,0),"W"));
        assert(mainTaken(0,5,10) && !mainTaken(1,9,10) && !mainTaken(0,4,10) && !mainTaken(0,0,0));
        assert(attackBeaten(0,7,10,100,false) && !attackBeaten(0,6,10,100,false) && !attackBeaten(1,9,10,100,false));
        assert(attackBeaten(0,5,10,900,false) && !attackBeaten(0,4,10,5000,false) && !attackBeaten(1,5,10,900,false));
        assert(!attackBeaten(0,29,41,538,true) && attackBeaten(0,29,41,900,true)); // 12 of them were still on the way
        assert(!attackBeaten(0,5,10,1100,true) && attackBeaten(0,5,10,1200,true) && !attackBeaten(1,9,10,1200,true));
        {
            Line line;
            assert(line.update(10,8,14)==Line::Holds && line.update(11,2,5)==Line::Holds); // strong side, then too few of them
            assert(line.update(12,3,7)==Line::Breaking && line.update(41,3,7)==Line::Breaking);
            assert(line.update(42,3,7)==Line::Broken);
            Line saved;
            saved.update(0,0,14);
            assert(saved.update(10,4,6)==Line::Breaking && saved.update(30,2,6)==Line::Holds && saved.update(45,3,6)==Line::Breaking);
        }
        Progress done;
        assert(done.next(p)==0 && !done.all(p));
        done.done[0]=done.banked=true;
        assert(done.next(p)==1 && done.completed()==1);

        assert(share(p,0)+share(p,1)+share(p,2)==100 && share(p,0)==mainShare);
        auto fight=[&](bool won,bool second,bool dead=false) {
            auto s=std::make_unique<dynamic::DynamicCampaignSlot>();
            s->ensureWorld();
            s->sectors[2].control=40;
            s->economy.commandPoints=10;
            dynamic::BattleResult b{};
            b.won=won;
            b.goals.count=2;
            b.goals.goals[1].kind=Kind::Site;
            b.goals.goals[1].type=Village;
            b.progress.done[0]=won; b.progress.done[1]=second; b.progress.platoonLost=dead;
            const auto r=dynamic::resolveOperation(*s,op,b).report;
            assert(r.goalCount==2 && r.goalCp==(second ? rewardCp : 0));
            return std::pair<int,int>(r.ctrlAfter,s->economy.commandPoints);
        };
        // The last objective brings the larger part of the ground. A lost platoon can't hold any of it.
        const int part=fight(true,false).first-40, all=fight(true,true).first-40;
        assert(part>0 && all-part>part && 40+part<70);
        {
            auto s=std::make_unique<dynamic::DynamicCampaignSlot>();
            s->ensureWorld();
            s->sectors[2].control=65;
            dynamic::BattleResult b{};
            b.won=true; b.goals.count=2; b.goals.goals[1].kind=Kind::Site;
            b.progress.done[0]=b.progress.done[1]=true; b.progress.platoonLost=true;
            const auto r=dynamic::resolveOperation(*s,op,b).report;
            assert(r.won && r.platoonLost && r.ctrlAfter==69 && r.ownerAfter==uint8_t(dynamic::SectorOwner::Contested));
        }
        assert(fight(true,true).second==fight(true,false).second+rewardCp);
        assert(fight(false,true).first==fight(false,false).first+dynamic::siteControl);
        // Holding the line is a full win. The garrison ahead of it adds to that, whole or in part,
        // and still counts when the line is lost.
        auto hold=[&](bool won,int hit,bool taken) {
            auto s=std::make_unique<dynamic::DynamicCampaignSlot>();
            s->ensureWorld();
            s->sectors[2].control=30;
            s->economy.commandPoints=10;
            auto line=op;
            line.opKind=2;
            dynamic::BattleResult b{};
            b.won=won;
            b.goals.count=2; b.goals.hold=true;
            b.goals.goals[1].kind=Kind::Site; b.goals.goals[1].type=Airfield;
            b.progress.done[0]=won; b.progress.done[1]=taken; b.progress.garrison=4; b.progress.hit=hit;
            const auto r=dynamic::resolveOperation(*s,line,b).report;
            assert(r.goalHold && r.guards==4 && r.guardsHit==hit && r.goalShare[0]==100 && r.goalShare[1]==holdBonus);
            assert(r.goalCp==(taken ? rewardCp : hit>=2 ? damageCp : 0));
            return int(r.ctrlAfter);
        };
        Plan line;
        line.count=2; line.hold=true; line.goals[1].kind=Kind::Site;
        Progress shot;
        assert(gained(line,shot)==100 && !shot.halved());
        shot.garrison=4; shot.hit=2;
        assert(gained(line,shot)==108 && shot.halved());
        shot.hit=4;
        assert(gained(line,shot)==100+holdDamage);
        shot.done[1]=true;
        assert(gained(line,shot)==100+holdBonus && worth(line,1)=="30% more ground");
        assert(hold(true,0,false)<hold(true,2,false) && hold(true,2,false)<hold(true,4,false) && hold(true,4,false)<hold(true,4,true));
        assert(hold(false,0,false)<hold(false,4,false) && hold(false,4,false)<hold(false,4,true));
    }

    chosen={};
    dynamic::enemyPlatoons=0;
    g_cfg.campaignMode=mode;
}

// Fifteen sectors open one battle for the capital. Only winning that ends the war.
static void checkFinalBattle() {
    // Ten steps fill any rack, an empty one included, and never overfill it.
    for (int full : {1200,20,12,4,1,0}) for (int start : {0,full/5,full}) {
        int n=start;
        for (int i=0;i<m1::resupply::steps;++i) n+=m1::resupply::refill(n,full);
        assert(n==full);
    }
    assert(!m1::resupply::refill(5,4));
    {
        using namespace m1::dynamic::spending;
        Pending order{9,3,0,2};
        order.support=Barrage|Resupply;
        m1::dynamic::DynamicEconomy eco{};
        eco.commandPoints=kBarrageCp+kResupplyCp-1;
        assert(!order.affordable(eco));
        eco.commandPoints=8;
        assert(order.settle(eco,9,4,0,2) && eco.commandPoints==8-kBarrageCp-kResupplyCp);
    }
    using namespace m1::dynamic;
    auto open=[](bool capitalBlue) {
        auto s=std::make_unique<DynamicCampaignSlot>();
        s->valid=1; s->campaignKey=7; s->theaterId=4;
        s->ensureWorld();
        for (int i=0;i<kMaxSectors;++i) if (i!=19 && i!=14 && i!=4) { s->sectors[i].owner=uint8_t(SectorOwner::Blue); s->sectors[i].control=100; }
        if (capitalBlue) { s->sectors[19].owner=uint8_t(SectorOwner::Blue); s->sectors[19].control=100; }
        s->repairMissionBoard();
        return s;
    };
    for (bool held : {false,true}) {
        auto s=open(held);
        assert(s->war()==War::Final && isFinale(s->missions[0]) && !s->missions[1].valid && s->validSlot());
        assert(s->missions[0].sectorIdx==19 && s->missions[0].opKind==(held ? 2 : 0));
        assert(held || s->sectors[19].fortified==3);
        assert(!expireMissions(s->missions,s->sectors,s->economy,16000));
        const auto m=missionAt(*s,0);
        assert(m.finale && m.valid && !s->repairMissionBoard());
        // Losing it, or losing the platoon in it, leaves the war open.
        for (bool won : {false,true}) {
            auto t=std::make_unique<DynamicCampaignSlot>(*s);
            BattleResult b{}; b.won=won; b.progress.platoonLost=won;
            const auto r=resolveOperation(*t,m,b).report;
            assert(r.finale && t->warEnd==DynamicCampaignSlot::Undecided);
        }
        BattleResult b{}; b.won=true;
        const auto r=resolveOperation(*s,m,b).report;
        assert(r.ownerAfter==uint8_t(SectorOwner::Blue) && r.ctrlAfter==100 && s->war()==War::Won);
        s->repairMissionBoard();
        for (const auto& q:s->missions) assert(!q.valid);
        assert(s->validSlot());
        s->warEnd=DynamicCampaignSlot::FreePlay;
        s->repairMissionBoard();
        assert(s->war()==War::Fighting && s->missions[0].valid && !isFinale(s->missions[0]));
    }
    // An old save past fifteen sectors swaps its board for the final battle.
    auto s=open(false);
    generateMissionBoard(s->missions,s->sectors,s->formations,s->economy,3,0,1);
    assert(s->repairMissionBoard() && isFinale(s->missions[0]));
    std::printf("Final battle, endings and free play OK\n");
}

static void checkStrongpoints() {
    using namespace m1::strongpoint;
    assert(!barrage(0,false).missions && !barrage(2,true).missions);
    assert(barrage(2,false).missions>barrage(1,false).missions && barrage(1,false).missions>=5 && barrage(1,false).smoke);
    assert(echelon(0)==0 && echelon(1)==3 && echelon(2)==4);
    auto open=[](float,float,float){return true;};
    auto flat=[](float,float){return 0.f;};
    for (int level=0;level<4;++level) {
        const auto plan=m1::strongpoint::plan(700,935,700,900,level,7u,open,flat);
        assert(plan.count==(level>=2 ? 2 : 1));
        for (int i=0;i<plan.count;++i) {
            const auto& p=plan.posts[i];
            assert(std::hypot(p.x-70000,p.z-93500)>=1300 && std::hypot(p.x-70000,p.z-90000)>=1050);
            assert(p.fz>.8f);
        }
    }
    assert(!plan(700,910,700,900,3,7u,open,flat).count);
    // More armor under earth, then under nets, at each level.
    int before=0;
    for (int level=0;level<4;++level) {
        int cover=0;
        for (int i=0;i<level;++i) { Dug d; d.vehicles=4; digIn(d,level,i); assert(d.nets<=d.bays && d.bays<=4); cover+=d.bays+d.nets; }
        assert(level ? cover>before : !cover);
        before=cover;
    }
    // The player's line stands beside the platoon and faces the enemy.
    for (int level=1;level<4;++level) {
        assert(!flanked(0,1,0,900) && !flanked(0,1,600,600) && flanked(0,1,900,0) && flanked(0,1,-900,100) && flanked(0,1,0,-50));
        assert(!movesOut(1) && !movesOut(2) && !movesOut(3) && movesOut(4) && movesOut(0x1c) && movesOut(0x4c));
        const auto line=planLine(700,900,0,1,level,7u,open,flat);
        assert(line.friendly && line.count==(level>=3 ? 2 : 1) && line.posts[0].at==(level>=2));
        for (int i=0;i<line.count;++i) {
            const float off=std::abs(line.posts[i].x-70000);
            assert(off>=150 && off<=460 && line.posts[i].fz==1);
        }
    }
    // Joined sections make one position with five men on its forward part, none in the rear spur.
    // Local v is the high bank: south for a trench drawn eastward.
    using m1::fieldworks::Kind;
    std::vector<m1::fieldworks::Placement> works{{Kind::Trench,1000,1000,1,0,40},{Kind::Trench,1040,1000,1,0,40},
        {Kind::Trench,1060,980,0,1,40},{Kind::Net,1000,1000,1,0,12},{Kind::Trench,3000,1000,-1,0,60}};
    const auto south=findTrenches(works,[](float,float) { return std::pair<float,float>{0,1}; });
    assert(south.size()==1 && std::abs(south[0].x-1020)<1);
    for (int i=0;i<5;++i) {
        const auto& m=south[0].men[i];
        assert(m.first>980 && m.first<1060 && std::abs(m.second-1000)<.1f);
        for (int k=0;k<i;++k) assert(std::abs(m.first-south[0].men[k].first)>10);
    }
    const auto north=findTrenches(works,[](float,float) { return std::pair<float,float>{0,-1}; });
    assert(north.size()==1 && north[0].x==3000);
    // Each side's bunkers answer to the other side's ammunition.
    using namespace m1::bunker;
    assert(effect(22,false)==Effect::Stun && effect(23,false)==Effect::Breach && effect(2,false)==Effect::Breach);
    assert(effect(38,true)==Effect::Stun && effect(40,true)==Effect::Breach && effect(11,true)==Effect::Breach);
    { // the action camera
        namespace cam=m1::action_cam; using cam::Director,cam::Cue,cam::Angle;
        Director d;
        auto cue=[](cam::Kind k,uint32_t who,uint32_t tick,float dist=0) { Cue c; c.kind=k; c.who=who; c.tick=tick; c.dist=dist; return c; };
        const uint32_t t=5000;
        assert(d.over(t) && d.cuts(cue(cam::Kind::Move,1,t),t));                       // anything beats nothing
        assert(d.score(cue(cam::Kind::Kill,1,t),t)>d.score(cue(cam::Kind::Aim,1,t),t) && d.score(cue(cam::Kind::Aim,1,t),t)>d.score(cue(cam::Kind::Move,1,t),t));
        assert(d.score(cue(cam::Kind::Kill,1,t,3000),t)<d.score(cue(cam::Kind::Kill,1,t),t) && d.score(cue(cam::Kind::Kill,1,t-400),t)==0); // far and old
        d.show(cue(cam::Kind::Move,1,t),t);
        assert(!d.cuts(cue(cam::Kind::Kill,2,t+50),t+50) && d.cuts(cue(cam::Kind::Kill,2,t+120),t+120));   // no flicker
        d.show(cue(cam::Kind::Kill,2,t+120),t+120);
        assert(!d.cuts(cue(cam::Kind::Move,3,t+400),t+400) && !d.cuts(cue(cam::Kind::Aim,3,t+400),t+400)); // let it burn
        assert(d.cuts(cue(cam::Kind::Move,3,t+700),t+700));
        assert(d.score(cue(cam::Kind::Move,1,t+700),t+700)<d.score(cue(cam::Kind::Move,3,t+700),t+700));   // somebody else's turn
        d.show(cue(cam::Kind::Aim,3,t+700),t+700);
        assert(!d.cuts(cue(cam::Kind::Aim,4,t+1000),t+1000));                          // not from one waiting tank to the next
        d.extend(t+1000,900); assert(!d.over(t+1800) && d.over(t+1900));
        d.end(t+1100); assert(d.over(t+1100));
        for (auto k:{cam::Kind::Kill,cam::Kind::Missile,cam::Kind::Aim,cam::Kind::Blast,cam::Kind::Move}) for (bool air:{false,true}) for (unsigned n=0;n<5;++n) assert(!cam::angles(k,air,n).empty());
        const cam::Vec at{100,10,200}, ahead{0,0,-1};
        const auto back=cam::frame(Angle::Shoulder,1,at,ahead,0), front=cam::frame(Angle::Front,1,at,ahead,0), other=cam::frame(Angle::Front,-1,at,ahead,0);
        assert(back.eye.z>at.z+15 && front.eye.z<at.z-15 && std::abs(front.eye.x+other.eye.x-2*at.x)<.01f && front.eye.y>at.y);
        const auto close=cam::frame(Angle::Front,1,at,ahead,1);
        assert(cam::length(close.eye-at)<cam::length(front.eye-at) && close.eye.x!=front.eye.x);
        assert(cam::yaw({0,0,-1})==0 && std::abs(cam::yaw({-1,0,0})-0x40000000)<1000 && std::abs(cam::pitch({0,1,-1})-0x20000000)<1000 && cam::pitch({0,-1,-1})<0);
    }
    { // the commander's machine gun
        using namespace m1::tc_gun;
        assert(want(35,13,500,false,false)>0 && want(29,1,100,false,false)==0 && want(33,1,100,false,false)==0); // infantry, not tanks or BMPs
        assert(want(0,13,500,false,false)<want(39,1,500,false,false) && want(0,13,500,true,false)<want(0,13,500,false,false));
        assert(!rifle(36) && !rifle(11) && rifle(66)->reach<rifle(67)->reach); // no rifles among AT weapons
        assert(risk(*rifle(67),100,0)>risk(*rifle(67),400,0) && risk(*rifle(67),200,10)<risk(*rifle(67),200,0) && risk(*rifle(67),20,0)<=.051f);
        assert(sees(0)==reach && sees(1)<1100 && sees(0,10)==reach*.75f && sees(0,30)==reach*.75f);
        assert(error(.7f,5,0)>1.7f*error(.7f,0,0) && error(.7f,10,0)>2.4f*error(.7f,0,0) && error(.1f,0,0)<error(1,0,0) && error(.7f,0,10)>error(.7f,0,0));
        // Splinters: a gamble under a barrage, nothing beyond 75 m. He takes cover long before they reach him.
        assert(splinters(true,75)==0 && splinters(false,25)==0 && splinters(true,10)>.25f && splinters(true,10)<.27f && splinters(true,40)<.08f);
        assert(splinters(false,5)<splinters(true,5) && alarming(true)>75 && alarming(false)>25);
        { // the commander's turret handle: up to 40 degrees a second, no overshoot, and the enemy nearest to his look
            const auto deg=[](double d) { return int32_t(d*turn*.017453292519943295); };
            int32_t left=deg(90); int ticks=0;
            for (float spool=0; std::abs(left)>deg(.2) && ticks<2000; ++ticks) { spool=std::min(1.f,spool+1/33.f); left-=slew(left,spool,1); assert(left>=0); }
            assert(ticks>225 && ticks<330 && slew(deg(-90),1,1)==-slew(deg(90),1,1) && std::abs(slew(deg(90),1,10)-deg(4))<1000);
            assert(slew(deg(1),1,20)==deg(1) && slew(deg(90),0,1)==0);
            assert(offLine({0,0,-1},{0,0,-500})<.01f && std::abs(offLine({0,0,-1},{-500,0,-500})-45)<.01f && offLine({0,0,-1},{0,0,9})>179);
            assert(commanding(6) && commanding(7) && !commanding(3) && !commanding(5) && !commanding(8));
        }
        auto about=[](uint32_t a,uint32_t b) { return std::abs(int(a-b))<1000; };
        assert(about(yaw({0,0,-100}),0) && about(pitch({0,0,-100}),0) && about(yaw({-100,0,0}),0x40000000u) && about(pitch({0,100,-100}),0x20000000u));
        auto still=lead({0,0,-600},{},{},1200), across=lead({0,0,-600},{10,0,0},{},1200), own=lead({0,0,-600},{10,0,0},{10,0,0},1200);
        { // The commander stands over his ring wherever the tank, turret and cupola point.
            using namespace m1::crewman;
            const Frame hull{{100,10,200},{1,0,0},{0,1,0},{0,0,1}};
            const auto ahead=cupola(hull,0,0), round=cupola(hull,3.14159265f,3.14159265f), left=cupola(hull,0,1.5707963f);
            assert(std::abs(ahead.at.x-100.551f)<.01f && std::abs(ahead.at.y-12.227f)<.01f && std::abs(ahead.at.z-199.992f)<.01f);
            assert(std::abs(round.at.x-99.449f)<.01f && std::abs(left.at.x-ahead.at.x)<.001f && left.back.x>.999f); // muzzle to the left
            struct Point { Vec pos,color; };
            std::vector<Point> out;
            mesh(ahead,{0,0,0},{{0,1,0}},true,out);
            assert(out.empty());
            for (float rise:{.1f,.5f,1.f}) for (float aim:{0.f,1.f}) for (bool detail:{false,true}) {
                out.clear();
                mesh(ahead,{rise,aim,.6f},{{0,1,0}},detail,out);
                assert(!out.empty() && out.size()%3==0 && out.size()<16000);
                float top=0;
                for (const auto& v:out) {
                    assert(std::isfinite(v.pos.x+v.pos.y+v.pos.z+v.color.x+v.color.y+v.color.z) && v.color.x>=0);
                    assert(std::abs(v.pos.x-ahead.at.x)<1 && std::abs(v.pos.z-ahead.at.z)<1);
                    top=std::max(top,v.pos.y-ahead.at.y);
                }
                assert(rise<1 || (top>.68f && top<.76f));
            }
        }
        assert(still.x==0 && across.x>4.9f && across.x<5.1f && own.x==0);
    }
    assert(effect(36,false)==Effect::Suppress && effect(36,true)==Effect::None);
    assert(effect(49,false)==Effect::Suppress && effect(49,true)==Effect::None && effect(65,true)==Effect::None);
    {
        // The crew leaves a buttoned-up tank alone beyond 400 m and fires on for six seconds after a reason to.
        Site quiet;
        assert(quiet.holds(800,true,false,5000) && !quiet.holds(800,false,false,5000) && !quiet.holds(390,true,false,5000));
        assert(!quiet.holds(800,true,false,5599) && quiet.holds(800,true,false,5600));
        assert(!quiet.holds(800,true,true,7000) && quiet.holds(800,true,false,7600));
        quiet.lastHit=8000;
        assert(!quiet.holds(800,true,false,10999) && quiet.holds(800,true,false,11599));
        // Machine guns hold a crew down for four seconds and never cut a sabot stun short.
        Site s; s.id=1;
        s.strike(49,1000,false);
        assert(s.suppressed(1399) && !s.suppressed(1400) && !s.breaches);
        s.strike(49,1300,false);
        assert(s.suppressed(1699) && !s.suppressed(1700));
        s.strike(22,2000,false);
        s.strike(49,2100,false);
        assert(s.suppressed(2799) && !s.suppressed(2800) && !s.destroyed());
        s.strike(49,2700,false);
        assert(s.suppressed(3099) && !s.suppressed(3100));
    }
    assert(effect(23,true)==Effect::None && effect(40,false)==Effect::None && effect(45,true)==Effect::None);
    assert(!plan(700,935,700,900,3,7u,[](float,float,float){return false;},flat).count);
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
    static_assert(m1::damage::Repairs::legacySize()+4==m1::damage::Repairs::olderSize());
    static_assert(m1::damage::Repairs::olderSize()+4==sizeof(m1::damage::Repairs));
    // A destroyed tank is away for 24 h of campaign time.
    m1::damage::Repairs gone{0x314d4445,23,4,2,90};
    using m1::damage::Repairs;
    static_assert(Repairs::newTankHours(0)==24 && Repairs::newTankHours(1)==12 && !Repairs::newTankHours(2));
    gone.wait[1]=Repairs::replacement;
    assert(gone.matches(23,4,2,95) && gone.missing()==2 && gone.waiting(1,97)==17 && gone.waiting(1,200)==0);
    m1::dynamic::spending::advanceTo(gone,98);
    assert(gone.wait[1]==16 && gone.hours==98);
    assert(!m1::dynamic::spending::accelerate(gone) && gone.wait[1]==16); // salvage repairs, it does not buy a tank
    m1::dynamic::spending::advanceTo(gone,113);
    assert(gone.missing()==2);
    m1::dynamic::spending::advanceTo(gone,114);
    assert(!gone.missing());
    gone.wait[3]=25;
    assert(!gone.matches(23,4,2,114));
    for (auto& h:gone.wait) h=24;
    gone.keepOne();
    assert(gone.missing()==14); // never without any tank
    // Crews that can go. The one that lost its tank stays, unless another gives up its own.
    assert(limit(15,0)==15 && limit(15,2)==13 && limit(15,8)==7 && limit(7,2)==7 && limit(13,2)==13);
    assert(limit(15,1)==7 && limit(15,6)==9 && limit(15,14)==1 && limit(15,7)==1 && limit(1,1)==1);
    for (unsigned missing=0;missing<15;missing++) for (unsigned want=1;want<16;want+=2) {
        const unsigned go=limit(want,missing);
        assert(validMask(go) && !(go&~want) && count(go)<=4-count(missing));
        int worn[4],took[4];
        for (int s=0;s<4;s++) worn[s]=missing&(1u<<s) ? 100 : s;
        assignHulls(worn,go,took);
        for (int s=0;s<4;s++) if (go&(1u<<s)) assert(!(missing&(1u<<took[s]))); // nobody drives a tank that is not there
    }
    // The news of a rest names the ground it cost.
    {
        using namespace m1::dynamic;
        assert(restNews(12,{},0)=="Rested 12h. Repairs and supply progressed.");
        assert(restNews(12,{},1)=="Rested 12h. 1 operation expired, no ground lost.");
        assert(restNews(24,{{"Radom",16}},1)=="Rested 24h. Missed 1 operation. Control fell in Radom (-16%).");
        const std::vector<Missed> three{{"Radom",16},{"Lodz",8},{"Brest",6}};
        assert(restNews(24,three,3)=="Rested 24h. Missed 3 operations. Control fell in Radom (-16%), Lodz (-8%) and Brest (-6%).");
        assert(restNews(24,three,3,80)=="Rested 24h. Missed 3 operations. Control fell in 3 sectors.");
        DynamicMission board[kMaxMissions]{};
        Sector places[kMaxSectors]{};
        places[2].valid=1; places[2].control=10;
        std::snprintf(places[2].name,sizeof places[2].name,"Radom");
        board[1].valid=1; board[1].sectorIdx=2; board[1].expiresAtTick=5; board[1].expiryPenalty=16;
        std::vector<Missed> missed;
        collectMissed(missed,board,places,4);
        assert(missed.empty());
        collectMissed(missed,board,places,5);
        assert(missed.size()==1 && missed[0].fell==10); // no more than there was
    }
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

    // Save + reload roundtrip, v1->v2 migration, and corruption rejection.
    auto path=(work/DynamicCampaignStore::kFileName).string();
    assert(store.save(path.c_str()));
    DynamicCampaignStore loaded{};
    assert(loaded.load(path.c_str()));
    assert(loaded.version==DynamicCampaignStore::kVersion);
    assert(loaded.find(0x11111111u) && loaded.find(0x22222222u));
    assert(loaded.find(0x22222222u)->lastWins==2 && loaded.find(0x22222222u)->clock.lastTick==2);
    assert(loaded.find(0x11111111u)->oobInitialized==1);

    // Build an exact v1 file (12-byte header + 8 * 84-byte slots = 684 bytes) and migrate to v3.
    std::string v1;
    uint32_t v1Hdr[3]={DynamicCampaignStore::kMagic,1u,loaded.nextSeq};
    v1.append(reinterpret_cast<const char*>(v1Hdr),12);
    for (const auto& s : loaded.slots)
        v1.append(reinterpret_cast<const char*>(&s),DynamicCampaignSlot::legacyV1Size());
    assert(v1.size()==684 && WriteTextFile(path+".v1",v1));
    DynamicCampaignStore migrated{};
    assert(migrated.load((path+".v1").c_str()) && migrated.version==DynamicCampaignStore::kVersion);
    auto* migB=migrated.find(0x22222222u);
    assert(migB && migB->lastWins==2 && migB->clock.lastTick==2 && migB->oobInitialized==0 && migB->worldInitialized==0);
    migrated.sync(makeSnap(0x22222222u,2,1,15,1),nullptr,&tick);
    assert(tick.changed && migB->oobInitialized==1 && migB->worldInitialized==1 && migB->formations[0].valid && migB->sectors[0].valid);

    // Build an exact v2 file (12-byte header + 8 * 760-byte slots = 6092 bytes) and migrate to v3.
    std::string v2;
    uint32_t v2Hdr[3]={DynamicCampaignStore::kMagic,2u,loaded.nextSeq};
    v2.append(reinterpret_cast<const char*>(v2Hdr),12);
    for (const auto& s : loaded.slots)
        v2.append(reinterpret_cast<const char*>(&s),DynamicCampaignSlot::legacyV2Size());
    assert(v2.size()==6092 && WriteTextFile(path+".v2",v2));
    DynamicCampaignStore mig2{};
    assert(mig2.load((path+".v2").c_str()) && mig2.version==DynamicCampaignStore::kVersion);
    auto* m2B=mig2.find(0x22222222u);
    assert(m2B && m2B->oobInitialized==1 && m2B->worldInitialized==0 && m2B->formations[0].valid);
    mig2.sync(makeSnap(0x22222222u,2,1,15,1),nullptr,&tick);
    assert(tick.changed && m2B->worldInitialized==1 && m2B->sectors[0].valid && m2B->missions[0].valid);

    // A v3 save keeps everything and starts with full records of nothing: fuel begins at the opening stock.
    std::string v3;
    uint32_t v3Hdr[3]={DynamicCampaignStore::kMagic,3u,loaded.nextSeq};
    v3.append(reinterpret_cast<const char*>(v3Hdr),12);
    for (const auto& s : loaded.slots)
        v3.append(reinterpret_cast<const char*>(&s),DynamicCampaignSlot::legacyV3Size());
    assert(v3.size()==15884 && WriteTextFile(path+".v3",v3));
    DynamicCampaignStore mig3{};
    assert(mig3.load((path+".v3").c_str()) && mig3.version==DynamicCampaignStore::kVersion);
    auto* m3B=mig3.find(0x22222222u);
    assert(m3B && m3B->worldInitialized==1 && !m3B->ledger.ready && !m3B->fuelShort(Side::Red));
    assert(!std::memcmp(m3B->sectors,loaded.find(0x22222222u)->sectors,sizeof m3B->sectors));
    mig3.sync(makeSnap(0x22222222u,2,1,15,1),nullptr,&tick);
    assert(tick.changed && m3B->ledger.ready && m3B->ledger.count==1 && m3B->ledger.percent(Side::Red)==75);
    assert(mig3.save((path+".v4").c_str()) && mig3.load((path+".v4").c_str()) && mig3.find(0x22222222u)->ledger.ready);

    {
        // One damaged campaign does not take the others with it.
        DynamicCampaignStore hurt=mig3;
        hurt.find(0x22222222u)->difficulty=9;
        FILE* f=std::fopen((path+".hurt").c_str(),"wb"); assert(f && std::fwrite(&hurt,sizeof hurt,1,f)==1); std::fclose(f);
        DynamicCampaignStore kept{}; int dropped=0;
        assert(kept.load((path+".hurt").c_str(),&dropped) && dropped==1);
        assert(!kept.find(0x22222222u) && kept.find(0x11111111u) && kept.validStore());
    }

    // Fuel: the opening sites cover what a full army uses, losing them drains it, and a raid burns it at once.
    for (int theater : {1, 4}) {
        DynamicCampaignSlot f{};
        CampaignSnapshot fs=makeSnap(0x33u,0,0,0);
        fs.theaterId=theater;
        f.resetForCampaign(fs,1);
        for (Side side : {Side::Blue, Side::Red}) {
            const auto flow=fuel::flow(f.sectors,f.formations,theater,side);
            assert(flow.net()>=0 && flow.net()<10 && f.ledger.percent(side)==75 && !f.fuelShort(side));
        }
        for (auto& s : f.sectors) if (s.owner==uint8_t(SectorOwner::Red)) s.owner=uint8_t(SectorOwner::Contested);
        int ticks=0;
        for (; !f.fuelShort(Side::Red); ++ticks) f.tickFuel(ticks+1);
        assert(ticks>=5 && ticks<=12 && f.ledger.fuel[0]>=750 && !f.fuelShort(Side::Blue));
        for (int i=0;i<40;++i) f.tickFuel(ticks+i+1);
        assert(f.ledger.fuel[1]==0 && f.ledger.burn(Side::Red,100)==0 && f.validSlot());
        // The record covers the whole war in a fixed number of points.
        for (int i=100;i<2000;++i) f.tickFuel(i);
        assert(f.ledger.count<=WarLedger::kSamples && f.ledger.count>=WarLedger::kSamples/2-1 && f.ledger.samples[0].tick==0);
        assert(f.ledger.samples[f.ledger.count-1].tick>=1900 && f.validSlot());
        f.ledger.fuel[0]=1001;
        assert(!f.validSlot());
    }
    {
        DynamicCampaignSlot f{};
        CampaignSnapshot fs=makeSnap(0x34u,0,0,0);
        fs.theaterId=4;
        f.resetForCampaign(fs,1);
        BattleResult b{};
        b.won=true; b.fuelBurned=fuel::kRaid;
        b.goals.count=2; b.goals.goals[1].kind=m1::objectives::Kind::Site; b.goals.goals[1].type=m1::objectives::Fuel;
        b.progress.done[1]=true;
        const auto r=resolveOperation(f,missionAt(f,0),b).report;
        assert(r.fuelBurned==40 && f.ledger.fuel[1]==750-400-fuel::kBattle && f.ledger.fuel[0]==750-fuel::kBattle);
        // Both armies refit at half speed when dry.
        for (auto& u : f.formations) u.supply=40;
        tickFormations(f.formations,0,0,true);
        for (const auto& u : f.formations) if (u.valid && u.posture!=uint8_t(Posture::Withdrawn) && u.posture!=uint8_t(Posture::Reserve))
            assert(u.supply==(u.side==uint8_t(Side::Blue) ? 45 : 50));
    }
    // An estimate always contains the truth, narrows with intel and is exact at 100%.
    for (int truth=0;truth<=100;truth+=5) for (int t=0;t<200;t+=7) {
        const auto poor=estimate(float(truth),100,55,77u,t), good=estimate(float(truth),100,95,77u,t), exact=estimate(float(truth),100,100,77u,t);
        assert(poor.lo<=truth && poor.hi>=truth && good.lo<=truth && good.hi>=truth && good.hi-good.lo<5);
        assert(poor.hi-poor.lo<=41 && exact.lo==truth && exact.hi==truth);
    }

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
    badSlot=loaded;
    badSlot.slots[0].formations[0].pools[0].count=250;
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

    std::printf("Dynamic campaign save, clock, isolation, LRU, v1 migration and corruption checks OK\n");
}

static void checkFormations() {
    using namespace m1::dynamic;

    Formation oob[kMaxFormations]{};
    seedOrderOfBattle(oob, 1, 1);
    int blue = 0, red = 0;
    for (const auto& f : oob) {
        assert(f.valid && f.validFormation() && f.totalAlive() == f.totalMax() && f.totalMax() > 0);
        if (f.side == uint8_t(Side::Blue)) ++blue;
        else ++red;
    }
    assert(blue == 6 && red == 6);
    assert(std::string(oob[0].name) == "1st Cav Armor Bn");
    assert(std::string(oob[6].name) == "11th Gds Tank Rgt");

    // Difficulty adjusts RED readiness/supply only.
    Formation hard[kMaxFormations]{}, easy[kMaxFormations]{};
    seedOrderOfBattle(hard, 1, 0);
    seedOrderOfBattle(easy, 1, 2);
    assert(hard[6].readiness > easy[6].readiness && hard[6].supply > easy[6].supply);
    assert(hard[6].totalMax() == easy[6].totalMax());

    // Exact native platoon planning without overflowing maxPlatoons or inventory.
    int pids[16]{}, cnts[16]{};
    Formation testBlue = makeFormation("Test", Side::Blue, 0, Posture::Defend, 1, FormationRole::Armor);
    testBlue.setPool(0, 0, 7); // 7 M1A2 -> 4 (pid 1) + 2 (pid 79) + 1 (pid 104)
    int np = planPlatoons(testBlue, 8, pids, cnts);
    assert(np == 3 && pids[0] == 1 && cnts[0] == 4 && pids[1] == 79 && cnts[1] == 2 && pids[2] == 104 && cnts[2] == 1);
    assert(planPlatoons(testBlue, 2, pids, cnts) == 2); // respects maxPlatoons cap

    np = planPlatoons(oob[6], 8, pids, cnts); // 11th Gds: 9 T-90E, 6 T-80U, 6 BMP-3, 2 2S6
    assert(np == 8 && pids[0] == 35 && cnts[0] == 3);
    int totalPlanned = 0;
    for (int i = 0; i < np; ++i) totalPlanned += cnts[i];
    assert(totalPlanned <= oob[6].totalAlive());

    // Apply exact losses, drop Attack -> Defend, then force withdrawal.
    assert(pickEngagedFormation(oob, Side::Red, 0) == 6);
    BattleLoss bl{};
    bl.add(27, 6); // 6 T-90E destroyed
    bl.add(28, 3); // 3 T-80U destroyed
    bl.add(31, 2); // 2 BMP-3 destroyed (11/23 lost -> 12/23 = 52% left)
    auto ls = applyLosses(oob[6], bl, false, 1);
    assert(ls.removed == 11 && ls.lostAttck && !ls.withdrew);
    assert(oob[6].pools[0].count == 3 && oob[6].pools[1].count == 3 && oob[6].posture == uint8_t(Posture::Defend));

    // Destroyed attachments must not erase other tank types.
    BattleLoss bl2{};
    bl2.add(29, 6);
    auto copy = oob[6];
    assert(!applyLosses(copy, bl2, false, 2).removed && copy.totalAlive() == 12);
    bl2.add(27, 3);
    bl2.add(28, 3);
    auto ls2 = applyLosses(oob[6], bl2, false, 2);
    assert(ls2.removed == 6 && ls2.withdrew && oob[6].posture == uint8_t(Posture::Withdrawn));
    // Withdrawn formation skipped in favor of theater reserve!
    int nextRed = pickEngagedFormation(oob, Side::Red, 0);
    assert(nextRed == 10 || nextRed == 11);

    // Fuel disruption halves RED resupply rate during strategic ticks.
    oob[6].supply = 40;
    int s0 = oob[6].supply;
    tickFormations(oob, 2, 0);
    assert(oob[6].supply == s0 + 5);
    oob[6].supply = 70;
    oob[6].readiness = 60;
    int beforeAlive = oob[6].totalAlive();
    auto ts = tickFormations(oob, 0, 0);
    assert(ts.reinforced >= 1 && oob[6].totalAlive() == beforeAlive + 1);
    // Damaged RED formation (<55%) receives downgraded older hull types!
    assert(oob[6].findPool(28) >= 0 || oob[6].findPool(29) >= 0);

    // Merging two shattered same-side Withdrawn formations consolidates survivors.
    Formation m[kMaxFormations]{};
    seedOrderOfBattle(m, 1, 1);
    m[7].pools[0].count = 2; m[7].pools[1].count = 1; m[7].pools[2].count = 0; m[7].pools[3].count = 0;
    m[7].posture = uint8_t(Posture::Withdrawn); m[7].supply = 30;
    m[9].pools[0].count = 1; m[9].pools[1].count = 2; m[9].pools[2].count = 0; m[9].pools[3].count = 0;
    m[9].posture = uint8_t(Posture::Withdrawn); m[9].supply = 30;
    int sumBefore = m[7].totalAlive() + m[9].totalAlive();
    auto ms = tickFormations(m, 0, 0);
    assert(ms.merged == 1 && m[7].mergedCount == 1 && m[9].posture == uint8_t(Posture::Depleted));
    assert(m[7].totalAlive() == sumBefore);

    std::printf("Persistent formations, OOB, downgrade, merge and platoon planning OK\n");
}

static void checkMissionRecovery() {
    using namespace m1::dynamic;
    // Poland, after Raid Lodz Ridge: every surviving RED unit is withdrawn.
    m1::CampaignSnapshot snap{};
    snap.valid = true; snap.repairKey = 123; snap.theaterId = snap.difficulty = 1;
    snap.serviceBranch = 2; snap.playerFront = 2; snap.elapsedHours = 78;
    snap.wins = 6; snap.losses = 1;
    DynamicCampaignStore store{};
    auto* s = store.sync(snap);
    assert(s);
    BattleLoss wipe{};
    for (int u = 0; u < BattleLoss::kUnits; ++u) wipe.add(u, 100);
    for (int i : {6, 8, 9, 11}) applyLosses(s->formations[i], wipe, false, 7);
    auto& rifle = s->formations[7];
    auto& shock = s->formations[10];
    for (Formation* unit : {&rifle, &shock}) {
        unit->readiness = 50;
        unit->posture = uint8_t(Posture::Withdrawn);
    }
    rifle.pools[0].count = 3; rifle.pools[1].count = 3; rifle.pools[2].count = 1;
    shock.pools[0].count = 0; shock.pools[1].count = 6; shock.pools[2].count = 1;
    assert(rifle.totalAlive() == 9 && shock.totalAlive() == 9);
    assert(pickEngagedFormation(s->formations, Side::Red, 2) == -1);
    for (auto& m : s->missions) m = {};
    s->selectedMission = 2;
    assert(store.save("empty-board.bin"));
    DynamicCampaignStore loaded{};
    assert(loaded.load("empty-board.bin"));
    DynamicCampaignTick tick{};
    auto* recovered = loaded.sync(snap, nullptr, &tick);
    assert(recovered && tick.changed && !tick.reset && !tick.ticksElapsed);
    assert(recovered->selectedMission == 0 && recovered->missions[0].front == 2);
    assert(!std::memcmp(s->formations, recovered->formations, sizeof s->formations));
    assert(!std::memcmp(s->sectors, recovered->sectors, sizeof s->sectors));
    auto* oob = recovered->formations;
    for (auto& m : recovered->missions) {
        assert(m.valid && m.opKind != 2 && m.expiresAtTick > 13);
        assert(m.redFormation == (m.front == 1 ? 7 : 10));
        int pids[8]{}, counts[8]{};
        assert(planPlatoons(oob[m.redFormation], 8, pids, counts) == (m.front == 1 ? 1 : 3));
    }
    const auto before = loaded;
    loaded.sync(snap, nullptr, &tick);
    assert(!tick.changed && !std::memcmp(&before, &loaded, sizeof loaded));

    // Respect the committed unit through AAR, even if a regular unit returns.
    oob[7].posture = uint8_t(Posture::Defend);
    assert(pickMissionFormation(oob, Side::Red, 2) == 7);
    assert(pickMissionFormation(oob, Side::Red, 2, 10) == 10);
    assert(pickMissionFormation(oob, Side::Red, 2, 0) == 7);
    applyLosses(oob[10], wipe, false, 8);
    assert(recovered->repairMissionBoard());
    for (auto& m : recovered->missions) assert(m.valid && m.redFormation == 7);

    // A single surviving vehicle cannot deploy a stock army. Rest must
    // actually replenish its unit before any missions become available.
    oob[7].pools[0].count = oob[7].pools[1].count = oob[7].pools[3].count = 0;
    oob[7].posture = uint8_t(Posture::Withdrawn);
    assert(recovered->repairMissionBoard() && !recovered->missions[0].valid);
    assert(!recovered->repairMissionBoard());
    for (int t = 0; t < 8 && !recovered->missions[0].valid; ++t) {
        recovered->clock.addRest(6);
        tickFormations(oob);
        recovered->repairMissionBoard();
    }
    assert(recovered->missions[0].valid && recovered->missions[0].redFormation == 7);
    assert(hasNativePlatoon(oob[7]) && oob[10].totalAlive() == 0);
    applyLosses(oob[7], wipe, false, 9);
    assert(recovered->repairMissionBoard());
    tickFormations(oob);
    assert(!recovered->repairMissionBoard() && pickMissionFormation(oob, Side::Red, 0) < 0);
    int b, r;
    assert(evaluateTheaterOutcome(recovered->sectors, oob, b, r) == TheaterOutcome::NatoVictory);

    // A downgraded pool added to a generic regiment starts full at 1/1.
    // Subsequent ticks still need to deliver vehicles for a complete platoon.
    Formation fragments[kMaxFormations]{};
    auto& fragment = fragments[6];
    fragment = makeFormation("Fragment", Side::Red, 0, Posture::Withdrawn, 1, FormationRole::Armor);
    fragment.setPool(0, 29, 12);
    fragment.pools[0].count = 1;
    for (int t = 1; t <= 4; ++t) {
        tickFormations(fragments);
        assert(fragment.totalAlive() == t + 1);
    }
    assert(fragment.findPool(30) >= 0 && hasNativePlatoon(fragment));

    // A withdrawn NATO unit can host the player's platoon, a wiped one cannot.
    for (int i = 0; i < 6; ++i) oob[i].posture = uint8_t(Posture::Withdrawn);
    assert(pickMissionFormation(oob, Side::Blue, 2) == 2);
    for (int i = 0; i < 6; ++i) applyLosses(oob[i], wipe, false, 10);
    assert(pickMissionFormation(oob, Side::Blue, 2) == -1);
    std::printf("Empty board, rearguard assignment, refit and annihilation OK\n");
}

static void checkStrategicResolution() {
    using namespace m1::dynamic;
    // Reproduce the callsigns and mixed sources of the Lodz encounter.
    BattleManifest manifest{};
    manifest.add(Side::Red, 0, 37, true);
    manifest.add(Side::Red, 1, 43, true);
    manifest.add(Side::Red, 2, 43, true);
    manifest.add(Side::Red, 3, 55, true);
    manifest.add(Side::Red, 18, 37, false);
    for (int i = 0; i < 3; ++i) {
        manifest.recordDeath(Side::Red, 0, 28);
        manifest.recordDeath(Side::Red, 1, 31);
        manifest.recordDeath(Side::Red, 2, 31);
        manifest.recordDeath(Side::Red, 18, 28);
        manifest.recordDeath(Side::Red, 20, 45);
        manifest.recordDeath(Side::Red, 21, 27);
    }
    for (int i = 0; i < 2; ++i) manifest.recordDeath(Side::Red, 3, 40);
    assert(manifest.redTotal.total() == 20 && manifest.redRoster.total() == 11);
    manifest.recordDeath(Side::Red, 0, 28);
    assert(manifest.redRoster.total() == 11);
    manifest.add(Side::Blue, 3, 0, true, 2);
    manifest.add(Side::Blue, 18, 1, false);
    for (int slot : {3, 3, 3, 18}) manifest.recordDeath(Side::Blue, slot, 0);
    assert(manifest.blueRoster.total() == 2 && manifest.blueTotal.total() == 4);
    manifest.add(Side::Red, 4, 56, true);
    manifest.recordDeath(Side::Red, 4, 49);
    assert(manifest.redRoster.counts[41] == 1 && !manifest.redRoster.counts[49]);

    CampaignSimulation sim{};
    sim.lodz(20);
    SimStep step{};
    assert(sim.advance({2, 6, false, 1, 11, 9, 2}, Strategy::Urgent, step));
    const auto& report = step.report;
    assert(step.deployed == 11 && report.redBattleLosses == 20 && report.redLosses == 11);
    assert(report.redAlive == 2 && !report.flipped && report.ctrlAfter == 68 && report.salvage == 20);
    sim.lodz(20);
    sim.state.formations[6].pools[0].count = 0;
    sim.state.sectors[11].control = 12;
    assert(sim.advance({2, 6, false, 1, 11, 9, 2}, Strategy::Urgent, step));
    assert(report.redAlive == 0 && report.flipped && report.ctrlAfter == 72);
    assert(sim.state.sectors[12].control == 40);

    // One reserve formerly appeared in three battles for seed 20.
    for (bool committed : {false, true}) {
        sim.fresh(1, 1, 20);
        auto& s = sim.state;
        for (int i = 6; i < kMaxFormations; ++i) if (i != 10) s.formations[i] = Formation{};
        s.economy.rngSeed = 20;
        auto ai = tickStrategicAi(s.formations, s.sectors, s.economy, 0, 1, 1, true, committed ? formationBit(10) : 0);
        assert(ai.offscreenBattles == (committed ? 0 : 1));
        assert(s.formations[10].battles == ai.offscreenBattles);
        s.formations[10].front = 0;
        assert(availableFormation(s.formations, Side::Red, 1, 0) == -1);
    }

    // Merging with only one free slot must leave excess vehicles with the donor.
    Formation units[kMaxFormations]{};
    for (int i : {0, 1}) {
        units[i] = makeFormation("Fragments", Side::Red, 0, Posture::Withdrawn, 1, FormationRole::Armor, 25, 5);
        units[i].setPool(0, 27, 4);
        units[i].setPool(1, 31, 12);
        units[i].pools[0].count = 3;
        units[i].pools[1].count = 0;
    }
    tickFormations(units);
    assert(units[0].totalAlive() == 4 && units[1].totalAlive() == 2);

    // A win at the deadline consumes only the played offer. The ignored
    // neighbor's penalty and deadline survive the refresh and a save/load.
    sim.fresh(1, 1, 100);
    auto& s = sim.state;
    s.economy.rngSeed = 11; // no offscreen engagements this tick
    s.missions[0].expiresAtTick = 1;
    s.missions[1].expiresAtTick = 2;
    s.missions[1].expiryPenalty = 12;
    s.missions[2].expiresAtTick = 5;
    assert(sim.advance({0, 6, false, 1, 1, 3, 0}, Strategy::Urgent, step));
    assert(!step.expired && s.sectors[2].control == step.report.ctrlAfter);
    auto& ignored = s.missions[1];
    assert(ignored.expiresAtTick == 2 && ignored.expiryPenalty == 12);
    DynamicCampaignStore db{};
    db.slots[0] = s;
    assert(db.save("deadlines.bin") && db.load("deadlines.bin"));
    auto& resumed = db.slots[0];
    resumed.repairMissionBoard();
    int old = resumed.sectors[ignored.sectorIdx].control;
    assert(expireMissions(resumed.missions, resumed.sectors, resumed.economy, 2) == 1);
    assert(resumed.sectors[ignored.sectorIdx].control == old - 12);
    assert(expireMissions(resumed.missions, resumed.sectors, resumed.economy, 2) == 0);
    resumed.repairMissionBoard(2);
    assert(resumed.missions[2].expiresAtTick == 5 && resumed.missions[1].expiresAtTick > 2);
    // Orders issued after a long operation receive a full clock.
    sim.fresh(1, 1, 11);
    assert(sim.advance({0, 24, false, 1, 1, 0, 0}, Strategy::Urgent, step));
    assert(s.missions[0].front == 0 && s.missions[0].expiresAtTick >= s.clock.lastTick + 3);
    std::printf("Lodz deployment, decisive capture, commitments, merge and saved deadlines OK\n");
}

static void checkSectorsAiAndSimulator() {
    using namespace m1::dynamic;

    // 1. Poland 20-sector map anchored to real airfields (359,855) and (1315,287).
    Sector sec[kMaxSectors]{};
    seedSectors(sec, 1);
    for (const auto& s : sec) assert(s.valid && s.validSector());
    assert(sec[0].kind == uint8_t(SectorKind::Airfield) && sec[0].gx == 359 && sec[0].gz == 855);
    assert(sec[4].kind == uint8_t(SectorKind::Airfield) && sec[4].gx == 1315 && sec[4].gz == 287);
    int b = 0, r = 0, c = 0;
    countSectorControl(sec, b, r, c);
    assert(b == 8 && r == 8 && c == 4);
    assert(sideControlsAirfield(sec, Side::Blue) && sideControlsAirfield(sec, Side::Red));
    auto tb = computeTheaterBonuses(sec, Side::Blue);
    assert(tb.cities >= 1 && tb.airfields == 1 && tb.reqBudgetBonus() >= 1 && tb.dailyCpBonus() >= 1 && tb.intelBonus() == 10);
    assert(activeSectorForFront(sec, 0) == 2); // Bydgoszcz Hub starts contested

    // Flipping a contested sector pushes the line of contact into the neighbor.
    auto out = applyBattleToSector(sec, 0, true, 6, true);
    assert(out.sectorIdx == 2 && out.flipped && out.newOwner == uint8_t(SectorOwner::Blue));
    assert(sec[3].owner == uint8_t(SectorOwner::Contested));
    assert(activeSectorForFront(sec, 0) == 3); // Olsztyn Depot now active!

    // Supply bonus reacts to Depot/Airfield ownership.
    int supBlue0 = sectorSupplyBonus(sec, Side::Blue, 0);
    int supRed0  = sectorSupplyBonus(sec, Side::Red, 0);
    assert(supBlue0 >= 3 && supRed0 >= 2);

    // 2. Dynamic mission board generation & expiration consequences.
    Formation oob[kMaxFormations]{};
    seedOrderOfBattle(oob, 1, 1);
    DynamicMission board[kMaxMissions]{};
    DynamicEconomy eco{};
    int mn = generateMissionBoard(board, sec, oob, eco, 0, 0, 1);
    assert(mn == 4 && board[0].valid && board[0].sectorIdx == 3);
    int beforeCtrl = sec[board[0].sectorIdx].control;
    int exp = expireMissions(board, sec, eco, 10);
    assert(exp == 4 && sec[board[0].sectorIdx].control < beforeCtrl);
    assert(eco.lastEventKind == uint8_t(EventKind::MissionExpire));

    // 3. Headless balance simulation: 500 Poland campaigns across Easy/Medium/Hard (10 days each).
    int totalOffscreen = 0, totalReserves = 0, totalExpired = 0;
    for (int diff = 0; diff <= 2; ++diff) {
        int bSum = 0, rSum = 0, bVeh = 0, rVeh = 0;
        const int runs = 167;
        for (int k = 0; k < runs; ++k) {
            auto sr = simulateHeadlessCampaign(1, diff, 40, 0x10000u + uint32_t(diff * 1000 + k));
            assert(sr.valid && sr.blueSectors + sr.redSectors + sr.contested == 20);
            bSum += sr.blueSectors;
            rSum += sr.redSectors;
            bVeh += sr.blueVehicles;
            rVeh += sr.redVehicles;
            assert(sr.battles > 0 && sr.battles + sr.idle <= 20 && sr.redRoster <= sr.redTotal);
            assert(sr.outcome != TheaterOutcome::Ongoing || sr.battles + sr.idle == 20);
            // Some seeds advance fast enough to supersede every ignored objective.
            totalExpired += sr.expired;
            totalOffscreen += sr.offscreen;
            totalReserves += sr.reserves;
        }
        std::printf("Headless sim diff=%d (%d runs, 10d): avg sectors NATO=%.1f OPFOR=%.1f | avg veh NATO=%.1f OPFOR=%.1f\n",
                    diff, runs, double(bSum)/runs, double(rSum)/runs, double(bVeh)/runs, double(rVeh)/runs);
    }
    // Corridor progress -> native front node mapping and theater outcome checks.
    Sector linkSec[kMaxSectors]{};
    seedSectors(linkSec, 1);
    assert(corridorProgressPct(linkSec, 0) == 50);
    assert(corridorNodeFromPct(100, 32) == 0);
    assert(corridorNodeFromPct(0, 32) == 31);
    assert(corridorNodeFromPct(50, 18) == 8 || corridorNodeFromPct(50, 18) == 9);
    // Applying a battle to a specific distant sector (front 3, BLU) leaves front 0 untouched.
    int front0Before = linkSec[2].control;
    auto distantOut = applyBattleToSectorIndex(linkSec, 17, true, 5, true);
    assert(distantOut.sectorIdx == 17 && distantOut.flipped && distantOut.newOwner == uint8_t(SectorOwner::Blue));
    assert(linkSec[2].control == front0Before && linkSec[18].owner == uint8_t(SectorOwner::Contested));
    assert(corridorProgressPct(linkSec, 3) > corridorProgressPct(linkSec, 0));

    Formation linkOob[kMaxFormations]{};
    seedOrderOfBattle(linkOob, 1, 1);
    int vb = 0, vr = 0;
    assert(evaluateTheaterOutcome(linkSec, linkOob, vb, vr) == TheaterOutcome::Ongoing);
    for (int i = 0; i < kMaxSectors; ++i) {
        linkSec[i].owner = uint8_t(SectorOwner::Blue);
        linkSec[i].control = 100;
    }
    assert(evaluateTheaterOutcome(linkSec, linkOob, vb, vr) == TheaterOutcome::NatoVictory && vb == 20);
    for (int i = 0; i < kMaxSectors; ++i) {
        linkSec[i].owner = uint8_t(SectorOwner::Red);
        linkSec[i].control = 0;
    }
    assert(evaluateTheaterOutcome(linkSec, linkOob, vb, vr) == TheaterOutcome::OpforVictory && vr == 20);
    // Wiping out all OPFOR formations also triggers NATO theater victory.
    seedSectors(linkSec, 1);
    for (int i = 6; i < kMaxFormations; ++i)
        for (int p = 0; p < linkOob[i].poolCount; ++p) linkOob[i].pools[p].count = 0;
    assert(evaluateTheaterOutcome(linkSec, linkOob, vb, vr) == TheaterOutcome::NatoVictory);

    assert(totalOffscreen > 0 && totalReserves > 0 && totalExpired > 0);
    std::printf("Sector map, front sync, theater outcome, mission expiry, strategic AI and 501-campaign headless sim OK\n");
}

static void checkAirOperations() {
    using namespace m1;
    AirLosses lost{};
    lost.record(9, 66, 0x4001, 1); // alive
    lost.record(9, 67, 0x8000, 2); // friendly
    lost.record(9, 69, 0x4000, 3); // transport
    lost.record(14, 70, 0x4000, 4);
    lost.record(9, 66, 0x4000, 1);
    lost.record(9, 66, 0x4000, 1); // repeated debrief
    assert(lost.helicopters == 1 && lost.jets == 1);
    AirWing wing{};
    wing.finish({61}, lost, false);
    assert(wing.helicopters == 5 && wing.jets == 4);
    wing.finish({65}, {2, 6}, true);
    assert(wing.helicopters == 5 && wing.jets == 2 && wing.refit == 1);
    wing.finish({}, {}, false);
    wing.finish({}, {}, false);
    assert(wing.helicopters == 6 && wing.jets == 3);
    {
        AirLosses six{};
        for (uint32_t id = 1; id < 9; ++id) six.record(9, 66, 0x4000, id);
        assert(six.helicopters == 6 && six.confirmed({61}) == 3 && six.confirmed({61, false, 2}) == 6 && six.confirmed({62, false, 2}) == 4);
        assert(gunship::givesWay(true, false, 1) && !gunship::givesWay(true, true, 3) && gunship::givesWay(true, true, 4) && !gunship::givesWay(false, false, 9));
    }
    {
        AirSituation day{}, night{};
        night.dark = true;
        int hinds = 0;
        for (unsigned seed = 0; seed < 2000; ++seed) {
            day.seed = night.seed = seed;
            const auto a = day.plan(OP_DIFF_HARD, 7, true), b = night.plan(OP_DIFF_HARD, 7, true);
            hinds += a.pid == 61;
            assert(b.pid != 61 && (b.pid != 0) == (a.pid != 0) && b.jets() == a.jets());
        }
        assert(hinds > 100);
        assert(!std::strcmp(dynamic::countWord(0), "no") && !std::strcmp(dynamic::countWord(3), "few") && !std::strcmp(dynamic::countWord(4), "several") && !std::strcmp(dynamic::countWord(10), "many"));
        assert(strongpoint::dugInText(3, "tanks", 80) == "A few tanks dug in" && strongpoint::dugInText(6, "tanks", 80) == "Several tanks dug in" &&
               strongpoint::dugInText(6, "tanks", 100) == "6 tanks dug in");
    }
    int seconds = 0, medium = 0, hard = 0, jets = 0, helos = 0, turned = 0, holdMedium = 0, holdHard = 0, holdTired = 0;
    for (unsigned seed = 0; seed < 10000; ++seed) {
        AirSituation a{};
        a.seed = seed;
        assert(!a.plan(OP_DIFF_EASY, 7).pid);
        auto flight = a.plan(OP_DIFF_HARD, 7);
        assert(a.plan(OP_DIFF_HARD, 7).pid == flight.pid);
        medium += a.plan(OP_DIFF_MEDIUM, 7).pid != 0;
        assert(!a.plan(OP_DIFF_EASY, 7, true).pid);
        holdMedium += a.plan(OP_DIFF_MEDIUM, 7, true).pid != 0;
        holdHard += a.plan(OP_DIFF_HARD, 7, true).pid != 0;
        const auto big = a.plan(OP_DIFF_MEDIUM, 7, true);
        assert(a.plan(OP_DIFF_HARD, 7).flights == 1 && (big.flights == 1 || (!big.jets() && big.size() <= AirWing::maxHelos)));
        seconds += big.flights == 2;
        assert(!a.plan(OP_DIFF_HARD, 7, true, true).pid && a.plan(OP_DIFF_HARD, 7, true, false).pid == a.plan(OP_DIFF_HARD, 7, true).pid);
        hard += flight.pid != 0;
        jets += flight.jets();
        helos += flight.pid && !flight.jets();
        auto impaired = a;
        impaired.fuelShort = true;
        if (impaired.plan(OP_DIFF_HARD, 7).pid) assert(flight.pid);
        holdTired += impaired.plan(OP_DIFF_HARD, 7, true).pid != 0;
        impaired = a;
        impaired.natoPatrols = true;
        auto patrolled = impaired.plan(OP_DIFF_HARD, 7);
        turned += flight.jets() && patrolled.intercepted;
        if (!flight.jets()) assert(patrolled.pid == flight.pid);
        impaired.runwayShort = true;
        if (!flight.jets()) assert(impaired.plan(OP_DIFF_HARD, 7).pid == flight.pid);
        impaired = a;
        impaired.wing.helicopters = 1;
        auto reduced = impaired.plan(OP_DIFF_HARD, 7);
        assert(!reduced.pid || reduced.jets());
        impaired.wing.jets = 1;
        assert(!impaired.plan(OP_DIFF_HARD, 7).pid);
        a.weather = FlightWeather::Overcast;
        assert(!a.plan(OP_DIFF_HARD, 7).jets());
        a.weather = FlightWeather::Storm;
        assert(!a.plan(OP_DIFF_HARD, 7).pid);
    }
    assert(medium > 3000 && medium < 4000 && hard > 6200 && hard < 7500);
    assert(seconds > 3000 && seconds < 4200);
    assert(turned > 700 && helos > 3500 && jets > 2400);
    // The enemy flies on most holds, unless raids have cut its fuel.
    assert(holdMedium > 7900 && holdHard > 9400 && holdTired < 5500);

    // v2 migration must preserve timers and isolate identical theaters by commander.
    TheaterStateStore db{};
    db.version = 2;
    db.slots[0].ResetForCampaign(1,1,6,1,80);
    db.slots[0].iadsTurns = 3;
    std::string legacy(reinterpret_cast<char*>(&db),8);
    for (auto& slot:db.slots) legacy.append(reinterpret_cast<char*>(&slot),408);
    assert(WriteTextFile("v2.bin",legacy));
    assert(db.Load("v2.bin"));
    CampaignSnapshot snap{};
    snap.valid = true;
    snap.theaterId = 1; snap.repairKey = 1; snap.wins = 6; snap.losses = 1; snap.elapsedHours = 80;
    auto& one = db.SyncForCampaign(snap);
    assert(one.iadsTurns == 3 && one.wing.helicopters == 6);
    one.wing.finish({61},{3,0},false);
    snap.repairKey = 2;
    auto& two = db.SyncForCampaign(snap);
    assert(two.iadsTurns == 0 && two.wing.helicopters == 6);
    snap.repairKey = 1;
    assert(db.Save("v3.bin") && db.Load("v3.bin") && db.SyncForCampaign(snap).wing.helicopters == 3);
    snap.wins = 0;
    assert(db.SyncForCampaign(snap).wing.helicopters == 6);
    std::printf("Air tasking, losses, patrols, weather and save isolation OK (%d medium, %d hard / 10000)\n",medium,hard);
}

// The racks always hold 40 rounds, whatever is pressed.
void checkLoadout() {
    using namespace m1::loadout;
    Load l;
    assert(l.valid() && presetOf(l)==Balanced);
    for (const auto& p:presets) assert(p.load.valid() && presetOf(p.load)==&p-presets);
    unsigned seed=7;
    for (int i=0;i<20000;++i) {
        seed=seed*1664525u+1013904223u;
        const Load was=l;
        const int kind=(seed>>8)%4, by=(seed>>12)%2 ? 1 : -1;
        const bool done=l.change(kind,by);
        assert(l.valid() && (done ? l.n[kind]==was.n[kind]+by : l==was));
    }
    l=Load{};
    while (l.change(Sabot,1)) {}
    assert(l.n[Sabot]==40);
    while (l.change(Sabot,-1)) {}
    assert(l.n[Sabot]==4 && l.n[Heat]==36);
    assert(suggest(10,16,3)==TankKiller && suggest(4,20,3)==BunkerBuster && suggest(4,20,0)==Balanced && suggest(0,0,0)==Balanced);
    Load r;
    assert(parse("12 20 6 2",r) && r==presets[BunkerBuster].load);
    assert(!parse("40 40 0 0",r) && !parse("20 12 4",r) && !parse("-4 36 8 0",r) && r==presets[BunkerBuster].load);
    std::puts("Loadout passed.");
}

// Laser and shells must find every part of a vehicle the gunner can see, and nothing beside it.
void checkVehicleShapes() {
    using namespace m1::shape;
    constexpr double m=256, half=3.14159265358979/2;
    const Vehicle* tank=of(30); // T-72M1
    assert(tank && !of(200));
    auto beam=[&](double yaw,double turret,double side,double up,double range) {
        const V3 from{0,1.83*m,0}, to{side*m,up*m,-range*m};
        V3 d{to.x-from.x,to.y-from.y,to.z-from.z};
        const double n=std::sqrt(dot(d,d)); d={d.x/n,d.y/n,d.z/n};
        return enter(*tank,upright({0,0,-range*m},yaw),turret,from,d)/m;
    };
    for (double range:{300.,900.,2000.,3500.}) for (double yaw:{half,-half}) {
        for (double x=-3.4;x<=3.4;x+=.2) assert(std::abs(beam(yaw,yaw,x,.9,range)-range)<4);  // side-on, nose to tail
        assert(beam(yaw,yaw,4.6,.9,range)<0 && beam(yaw,yaw,-4.6,.9,range)<0);
        assert(beam(yaw,yaw,0,2.5,range)>0 && beam(yaw,yaw,0,3.6,range)<0);                   // turret roof, sky
        assert(beam(yaw,yaw,3.2,2.6,range)<0 && beam(yaw,yaw,-3.2,2.6,range)<0);              // over the engine deck
    }
    for (double yaw:{0.,2*half}) {
        assert(beam(yaw,yaw,1.6,.9,900)>0 && beam(yaw,yaw,-1.6,.9,900)>0);                    // head-on
        assert(beam(yaw,yaw,2.2,.9,900)<0 && beam(yaw,yaw,-2.2,.9,900)<0);
    }
    for (const auto& s:vehicles) assert(s.hull.halfWidth>200 && s.hull.front<s.hull.back && s.hull.bottom<s.hull.top);
    // Zone as the stock code reads it: a side shot is a side hit from nose to tail.
    auto zone=[&](V3 d,double heading,bool turret) {
        const V3 o=facing(d,turret);
        const double up=std::atan2(o.y,std::hypot(o.x,o.z)), off=std::abs(std::remainder(std::atan2(-o.x,-o.z)-heading,4*half));
        return (up>half/3 ? 3 : 0)+(off>half*2/3)+(off>half*3/2);
    };
    const V3 north{0,0,-1};               // the round flies along -z, the way a heading of 0 points
    assert(zone(north,2*half,false)==0 && zone(north,half,false)==1 && zone(north,-half,false)==1 && zone(north,0,false)==2);
    assert(zone(north,2*half,true)==3 && zone(north,half,true)==4 && zone(north,0,true)==5);
    // Ordinary flank hits, up to 2 m either side of the middle: always the side, at the same height.
    for (double at=-2;at<=2;at+=.25) for (double up:{.8,2.}) {
        const V3 was{at*m,up*m,2*m}, o=turnToward(was,0,900*m);
        assert(std::abs(std::hypot(o.x,o.z)-std::hypot(was.x,was.z))<1 && o.y==was.y);
        const double off=std::abs(std::remainder(std::atan2(-o.x,-o.z)-half,4*half));
        assert(off>half*2/3 && off<half*3/2);
    }
    assert(turnToward({1,2,3},0,0).x==1);
    std::puts("Vehicle shapes passed.");
}

// An INI from before v2.0 keeps the player's own choices. Fixed settings are ignored and not written back.
static void checkSettings(const std::filesystem::path& work) {
    auto feed=[](m1::Config& c,const char* text) {
        char key[128],val[128];
        std::string all=text;
        for (size_t a=0,b;a<all.size();a=b+1) {
            b=std::min(all.find('\n',a),all.size());
            if (m1::settings::split(all.substr(a,b-a).c_str(),key,val)) m1::settings::read(c,key,val);
        }
    };
    const m1::Config fresh{};
    m1::Config c{};
    feed(c,"# note\nDrawDistance = 0\nFoliage3D = 0\nEnhancedDamage = 0\nLanMultiplayer = 0\nGamma = 9\nMSAA = 2\n"
           "GunnerMouseMode = 2\nLockMouse = 0\nCampaignMode = 2\nAmmoLoad = 20 12 4 4\nNetPlayerName = Red One\nNetJoinAddress = \nAudioSfxVol =\n");
    assert(c.foliageMode==fresh.foliageMode);
    assert(c.enhancedDamage==fresh.enhancedDamage && c.lanMultiplayer==fresh.lanMultiplayer);
    assert(c.gamma==1.6f && c.msaaSamples==2 && c.gunnerMouseMode==0 && fresh.lockMouse && !c.lockMouse && c.campaignMode==2 && c.ammoLoad[0]==20);
    assert(!std::strcmp(c.netPlayerName,"Red One") && !c.netJoinAddress[0] && c.audioSfxVol==fresh.audioSfxVol);

    const auto ini=(work/"settings.ini").string(), cfg=(work/"game.cfg").string();
    FILE* f=std::fopen(ini.c_str(),"w"); assert(f);
    m1::settings::write(f,c); std::fclose(f);
    std::ifstream in(ini); std::string text((std::istreambuf_iterator<char>(in)),{});
    assert(text.find("DrawDistance")==std::string::npos && text.find("LanMultiplayer")==std::string::npos);
    m1::Config again{};
    feed(again,text.c_str());
    assert(again.msaaSamples==2 && again.campaignMode==2 && again.gamma==1.6f && !std::strcmp(again.netPlayerName,"Red One"));

    for (auto old:{"CampaignMode = 1","CampaignMode = 2"}) { m1::Config u{}; u.campaignMode=0; feed(u,old); assert(u.campaignMode==m1::CAMPAIGN_DYNAMIC); }
    assert(fresh.commanderGun && again.commanderGun);
    assert(fresh.commanderVoice && again.commanderVoice); // on unless the player turns it off
    assert(fresh.muteCrewOutside==1 && again.muteCrewOutside==1); // the action camera is quiet unless the player wants the crew
    again.commanderVoice=false; again.muteCrewOutside=2;
    f=std::fopen(ini.c_str(),"w"); assert(f); m1::settings::write(f,again); std::fclose(f);
    { std::ifstream off(ini); std::string s((std::istreambuf_iterator<char>(off)),{}); m1::Config u{}; feed(u,s.c_str()); assert(!u.commanderVoice && u.muteCrewOutside==2); }
    { m1::Config u{}; feed(u,"CampaignMode = 0"); assert(u.campaignMode==m1::CAMPAIGN_ORIGINAL); }

    // game.cfg: music is the player's, the renderer is not, and the names behind them stay.
    int v[4]={0,0,0,0}; char names[18]="HOSTNAME";
    f=std::fopen(cfg.c_str(),"wb"); assert(f); std::fwrite(v,4,4,f); std::fwrite(names,1,18,f); std::fclose(f);
    m1::settings::fixGameCfg(cfg.c_str());
    f=std::fopen(cfg.c_str(),"rb"); assert(f); assert(std::fread(v,4,4,f)==4);
    char after[18]{}; assert(std::fread(after,1,18,f)==18 && std::fgetc(f)==EOF); std::fclose(f);
    assert(v[0]==0 && v[1]==1 && v[2]==1 && v[3]==1 && !std::memcmp(names,after,18));

    // A file from before v2.0 is replaced; one written by this version is kept.
    auto current=[&](const char* s) {
        FILE* g=std::fopen(ini.c_str(),"w"); assert(g); std::fputs(s,g); std::fclose(g);
        g=std::fopen(ini.c_str(),"r"); const bool ok=m1::settings::current(g);
        char first[8]{}; assert(std::fgets(first,2,g) && first[0]==s[0]); std::fclose(g);
        return ok;
    };
    assert(current(text.c_str()) && current("SettingsVersion = 2\nSkipIntro = 1\n"));
    assert(!current("SkipIntro = 1\nDrawDistance = 3\n") && !current("SettingsVersion = 1\n"));
    std::puts("Player settings kept, fixed settings ignored, old settings replaced, game.cfg repaired");
}

// AI smoke grenades: for a crew that is leaving or cannot fight, not for every hit.
m1::smoke::Context fighting() {
    using namespace m1::smoke;
    Context c{};
    c.hasCommander = true;
    c.banksLeft = true;
    c.hasGunner = true;
    c.hasDriver = true;
    c.aliveCrew = 4;
    c.hasAmmo = true;
    c.hasTarget = true;
    c.knowsShooter = true;
    c.sinceLastSmokeTicks = -1;
    c.roll = 50;
    return c;
}

void checkSmoke() {
    using namespace m1::smoke;
    // Hard guards: player tank, dead commander, empty banks never pop.
    {
        auto c = fighting();
        c.isPlayer = true;
        c.onFire = true;
        auto d = decide(c);
        assert(!d.pop && d.reason == Reason::Player);
    }
    {
        auto c = fighting();
        c.hasCommander = false;
        c.onFire = true;
        auto d = decide(c);
        assert(!d.pop && d.reason == Reason::NoCommander);
    }
    {
        auto c = fighting();
        c.banksLeft = false;
        c.onFire = true;
        auto d = decide(c);
        assert(!d.pop && d.reason == Reason::NoSmoke);
    }

    // Fighting crew holds smoke on routine hits, bounces, and track/laser hits.
    {
        auto c = fighting();
        c.dmg = 0x01; // track hit
        c.dmgChanged = true;
        c.roll = 0; // even lowest roll
        auto d = decide(c);
        assert(!d.pop && d.reason == Reason::CanFight);
    }
    {
        auto c = fighting();
        c.dmg = 0x19; // prior damage (track + thermal + viewer)
        c.dmgChanged = false; // repeat 0-damage bounce!
        c.penetrated = false;
        c.roll = 0;
        auto d = decide(c);
        assert(!d.pop && d.reason == Reason::CanFight);
    }

    // Emergency cases always pop and bypass bank cooldown.
    {
        auto c = fighting();
        c.onFire = true;
        c.sinceLastSmokeTicks = 100;
        auto d = decide(c);
        assert(d.pop && d.reason == Reason::OnFire);
    }
    {
        auto c = fighting();
        c.dmg = 0x02; // engine out
        c.hasGunner = false;
        c.sinceLastSmokeTicks = 100;
        assert(isOutOfAction(c.aliveCrew, c.hasDriver, c.hasGunner, c.hasAmmo, c.dmg));
        auto d = decide(c);
        assert(d.pop && d.reason == Reason::OutOfAction);
    }
    {
        auto c = fighting();
        c.aliveCrew = 1; // crew about to bail
        auto d = decide(c);
        assert(d.pop && d.reason == Reason::OutOfAction);
    }

    // Cooldown stops instant double-dumping in non-emergencies.
    {
        auto c = fighting();
        c.pullingBack = true;
        c.sinceLastSmokeTicks = kCooldownTicks - 1;
        c.roll = 0;
        auto d = decide(c);
        assert(!d.pop && d.reason == Reason::Cooldown);
        c.sinceLastSmokeTicks = kCooldownTicks;
        d = decide(c);
        assert(d.pop && d.reason == Reason::PullingBack);
    }

    // Cannot shoot back (still mobile) pops smoke.
    {
        auto c = fighting();
        c.hasGunner = false;
        auto d = decide(c);
        assert(d.pop && d.reason == Reason::CantShootBack);
    }
    {
        auto c = fighting();
        c.hasAmmo = false;
        auto d = decide(c);
        assert(d.pop && d.reason == Reason::CantShootBack);
    }

    // Tactical cases: pulling back, unseen shooter, unreachable shooter, unknown threat.
    {
        auto c = fighting();
        c.pullingBack = true;
        c.roll = 74; assert(decide(c).pop && decide(c).reason == Reason::PullingBack);
        c.roll = 75; assert(!decide(c).pop && decide(c).reason == Reason::CanFight);
    }
    {
        auto c = fighting();
        c.cantSeeShooter = true;
        c.roll = 74; assert(decide(c).pop && decide(c).reason == Reason::CantSeeShooter);
        c.roll = 75; assert(!decide(c).pop);
    }
    {
        auto c = fighting();
        c.cantReachShooter = true;
        c.roll = 69; assert(decide(c).pop && decide(c).reason == Reason::CantReachShooter);
        c.roll = 70; assert(!decide(c).pop);
    }
    {
        auto c = fighting();
        c.unknownThreat = true;
        c.hasTarget = false;
        c.roll = 54; assert(decide(c).pop && decide(c).reason == Reason::UnknownThreat);
        c.roll = 55; assert(!decide(c).pop);
        c.hasTarget = true; // has target to fight -> does not blindly pop
        c.roll = 0;
        assert(!decide(c).pop);
    }

    // Doubtful cases: occasional rather than never.
    {
        auto c = fighting();
        c.penetrated = true;
        c.dmg = 0x08; // optics hit
        c.dmgChanged = true;
        c.roll = 19; assert(decide(c).pop && decide(c).reason == Reason::Doubtful);
        c.roll = 20; assert(!decide(c).pop && decide(c).reason == Reason::CanFight);
    }
    {
        auto c = fighting();
        c.penetrated = true;
        c.dmg = 0;
        c.roll = 9;  assert(decide(c).pop && decide(c).reason == Reason::Doubtful);
        c.roll = 10; assert(!decide(c).pop && decide(c).reason == Reason::CanFight);
    }
    {
        auto c = fighting();
        c.dmg = 0x40; // GPS out, fresh damage, direct hit
        c.dmgChanged = true;
        c.splash = false;
        c.roll = 9;  assert(decide(c).pop && decide(c).reason == Reason::Doubtful);
        c.roll = 10; assert(!decide(c).pop);
    }

    {
        auto c = fighting();
        c.abandoned = true; // hits on an empty tank
        c.onFire = true;
        assert(!decide(c).pop);
    }
    assert(hasLaunchers(0) && hasLaunchers(29) && hasLaunchers(32) && !hasLaunchers(42) && !hasLaunchers(5));
}
// The crew that climbs out of an abandoned vehicle.
void checkBailout() {
    using namespace m1::bailout;
    namespace cam=m1::action_cam;
    assert(aboard(0,15)==15 && aboard(29,15)==14 && aboard(42,15)==(1u<<Driver|1u<<Commander) && aboard(0,1u<<Gunner)==1u<<Gunner);
    auto slope=[](float x,float z){ return .1f*x+.05f*z; };
    struct Point { Vec at, color; };
    for (const auto& v : m1::shape::vehicles) for (int turn=0;turn<8;++turn) for (const bool burning : {false,true}) {
        if (v.hull.top>1000) continue; // aircraft and ships
        const float a=turn*.785398f, c=std::cos(a), s=std::sin(a);
        Party p; p.vehicle=16777216u+unsigned(turn); p.unit=v.unit; p.crew=aboard(v.unit,15); p.burning=burning;
        const Frame hull{{100,slope(100,200),200},{c,0,s},{0,1,0},{-s,0,c}};
        plan(p,hull,a*2,{0,0,-3},slope,[](Vec,Vec){ return true; });
        assert(int(p.men.size())==seats(v.unit));
        const float half=v.hull.halfWidth/256.f;
        for (const auto& m : p.men) {
            // Lands beside the hull, not in it, and ends well away from it, on the ground.
            const Vec d=m.land-hull.at, far_=m.goal-hull.at;
            assert(std::abs(d.x*hull.right.x+d.z*hull.right.z)>half+.9f);
            if (std::hypot(far_.x,far_.z)<=20 || far_.z>=0) std::fprintf(stderr,"unit %d turn %d runs %.1f %.1f\n",v.unit,turn,far_.x,far_.z);
            assert(std::hypot(far_.x,far_.z)>20 && far_.z<0);
            Vec was{}; bool seen=false;
            for (float t=0;t<25;t+=.05f) {
                const auto now=act(m,t,slope);
                if (!now.seen) { assert(t<=m.delay+.001f); continue; }
                assert(std::isfinite(now.at.x+now.at.y+now.at.z+now.ahead.x+now.ahead.z));
                assert(std::abs(dot(now.ahead,now.ahead)-1)<.01f);
                if (seen) { const Vec step=now.at-was; if (dot(step,step)>=.25f) std::fprintf(stderr,"unit %d at %.2f s: %.2f %.2f %.2f\n",v.unit,t-m.delay,step.x,step.y,step.z); assert(dot(step,step)<.5f*.5f); } // no jumps in the picture
                was=now.at; seen=true;
                const auto b=body(now);
                for (int i : {0,1}) {
                    assert(std::sqrt(dot(b.knee[i]-b.hip[i],b.knee[i]-b.hip[i]))<.55f && std::sqrt(dot(b.foot[i]-b.knee[i],b.foot[i]-b.knee[i]))<.55f);
                    assert(std::isfinite(b.elbow[i].x+b.elbow[i].y+b.elbow[i].z+b.hand[i].y+b.toe[i].z));
                }
            }
            const auto end=act(m,25,slope);
            assert(end.prone==1 && std::hypot(end.at.x-m.goal.x,end.at.z-m.goal.z)<.01f && std::abs(end.at.y-slope(end.at.x,end.at.z))<.01f);
        }
    }
    // A hit on their side of the tank kills the men at the track. The tank shields them from the other side.
    assert(deadly(Round::Solid,true,.9f,2)==1 && deadly(Round::Blast,true,.9f,2)==1 && deadly(Round::Blast,true,-.9f,4)==0);
    assert(deadly(Round::Solid,true,0,2)==.5f && deadly(Round::Cannon,true,1,2)<.5f && deadly(Round::Small,true,1,1)==0);
    assert(deadly(Round::Artillery,false,1,5)==1 && deadly(Round::Artillery,false,-1,5)<.3f && deadly(Round::Artillery,true,0,3)==1);
    assert(deadly(Round::Artillery,false,1,40)==0 && deadly(Round::Blast,false,1,20)==0 && deadly(Round::Solid,false,1,3)==0);
    assert(burstRisk(65,300,1)>burstRisk(67,300,1) && burstRisk(67,300,1)>burstRisk(66,300,1) && burstRisk(65,900,1)<burstRisk(65,300,1));
    assert(burstRisk(65,100,-.5f)==0 && burstRisk(66,300,0)>0 && burstRisk(65,1,1)<=.4f);
    { Party p; p.crew=1u<<Driver|1u<<Loader; assert(seatOf(p,0)==Loader && seatOf(p,1)==Driver && seatOf(p,2)==-1); }
    // Fixing a track: out, to work beside the hull, and back inside, without jumps, from any moment.
    for (const auto& v : m1::shape::vehicles) for (int turn=0;turn<8;++turn) for (const float recall : {.2f,2.f,3.f,3.6f,4.4f,9.f}) {
        if (v.hull.top>1000 || seats(v.unit)==2 || v.hull.back-v.hull.front<4*256) continue;
        const float a=turn*.785398f, c=std::cos(a), s=std::sin(a), half=v.hull.halfWidth/256.f;
        const Frame hull{{100,slope(100,200),200},{c,0,s},{0,1,0},{-s,0,c}};
        Party p; p.vehicle=16777216u; p.unit=v.unit; p.crew=aboard(v.unit,15);
        planRepair(p,hull,a*2,{0,0,-3},slope);
        assert(p.men.size()==2 && (p.crew>>Driver&1));
        assert(std::hypot(p.men[0].goal.x-p.men[1].goal.x,p.men[0].goal.z-p.men[1].goal.z)>.8f);
        for (const auto& m : p.men) {
            if (v.unit==0 && !turn && recall==9.f) std::printf("Track: at work after %.1f s, back in %.1f s\n",m.delay+climbing+way(m).walk+way(m).fall+way(m).step,homeward(m));
            assert(homeward(m)<homeTicks/100.f);
            Vec was{}, looked{}; bool seen=false;
            for (float t=0;t<recall+homeTicks/100.f+.1f;t+=.02f) {
                const float back=t>=recall ? t-recall : -1;
                const auto now=repairing(m,t,back,slope);
                if (!now.seen) { seen=false; continue; }
                assert(std::isfinite(now.at.x+now.at.y+now.at.z) && std::abs(dot(now.ahead,now.ahead)-1)<.02f);
                if (seen) { const Vec step=now.at-was; assert(dot(step,step)<.25f*.25f); }
                was=now.at; seen=true;
                const auto b=body(now);
                for (int i : {0,1}) assert(std::isfinite(b.hand[i].x+b.hand[i].y+b.elbow[i].z+b.knee[i].y));
                if (now.work==1) {
                    const Vec d=now.at-hull.at;
                    assert(std::abs(d.x*hull.right.x+d.z*hull.right.z)>half+.6f && dot(now.ahead,Vec{d.x,0,d.z})<0); // outside, facing the tank
                }
            }
            assert(!repairing(m,recall+homeTicks/100.f,homeTicks/100.f,slope).seen);
            if (recall==9.f) assert(repairing(m,8.9f,-1,slope).work==1);
            for (const float hitAt : {1.8f,3.f,8.f}) if (repairing(m,hitAt,-1,slope).seen) { // killed on the way or at work: he lies beside the tank
                const auto down=shown(m,hitAt+5,-1,5,slope);
                const Vec d=down.at-hull.at;
                assert(down.seen && down.dead && down.prone==1 && std::abs(d.x*hull.right.x+d.z*hull.right.z)>half+.6f &&
                       std::abs(down.at.y-slope(down.at.x,down.at.z))<.01f);
            }
        }
    }
    // They work at the broken track, whatever way the tank points.
    for (int turn=0;turn<8;++turn) for (const float side : {-1.f,1.f}) {
        const float a=turn*.785398f, c=std::cos(a), s=std::sin(a);
        const Frame hull{{0,0,0},{c,0,s},{0,1,0},{-s,0,c}};
        Party p; p.vehicle=16777216u; p.unit=0; p.crew=15;
        planRepair(p,hull,0,hull.right*side,[](float,float){ return 0.f; });
        for (const auto& m : p.men) assert(dot(m.goal,hull.right)*side>1.5f);
    }
    // A tank that is pushed and turned takes the living men at its side along. The dead stay.
    {
        const auto flat=[](float,float){ return 0.f; };
        const Frame was{{10,0,20},{1,0,0},{0,1,0},{0,0,1}}, is{{14,0,17},{0,0,1},{0,1,0},{-1,0,0}};
        Repair r; r.party.vehicle=16777216u; r.party.crew=15; r.hull=was; r.fell[1]=5;
        planRepair(r.party,was,0,was.right,flat);
        const auto old=r.party.men;
        follow(r,is,flat);
        const Vec a=old[0].goal-was.at, b=r.party.men[0].goal-is.at;
        assert(std::abs(dot(a,was.right)-dot(b,is.right))<.001f && std::abs(dot(a,was.back)-dot(b,is.back))<.001f);
        assert(r.party.men[1].goal.x==old[1].goal.x && r.party.men[1].goal.z==old[1].goal.z);
    }
    // A broken track stops the tank, from either direction and without rolling back.
    assert(m1::driving::brokenTrackBrake(2745,1)==2738 && m1::driving::brokenTrackBrake(-2745,1)==-2738);
    assert(m1::driving::brokenTrackBrake(5,1)==0 && m1::driving::brokenTrackBrake(-5,1)==0 && m1::driving::brokenTrackBrake(900,0)==900);
    {
        using namespace m1::driving;
        constexpr int degree=11930465;
        assert(turnsFront(0) && turnsFront(29) && !turnsFront(32) && !turnsFront(34) && !turnsFront(88));
        assert(!keepsTurning(10*degree,false) && keepsTurning(-13*degree,false) && keepsTurning(5*degree,true) && !keepsTurning(-2*degree,true));
        assert(keepsTurning(INT32_MIN,false));
    }
    // One track turns the hull slowly, both ways, and never past the order.
    assert(m1::driving::pivotStep(1000)==1000 && m1::driving::pivotStep(-0x40000000)==-m1::driving::pivotStep(0x40000000));
    assert(m1::driving::pivotStep(0x40000000)>167000000 && m1::driving::pivotStep(0x40000000)<168000000);
    // Solid things all around: they still get clear of the hull.
    Party walled; walled.vehicle=16777217; walled.unit=29; walled.crew=14;
    plan(walled,{{0,0,0},{1,0,0},{0,1,0},{0,0,1}},0,{1,0,0},[](float,float){ return 0.f; },[](Vec,Vec){ return false; });
    for (const auto& m : walled.men) { const float d=std::hypot(m.goal.x-m.land.x,m.goal.z-m.land.z); assert(d>6 && d<13); }
    std::vector<Point> out;
    for (const float t : {.5f,2.f,3.5f,8.f,20.f}) for (const bool thermal : {false,true})
        mesh(act(walled.men[0],t+walled.men[0].delay,slope),false,Light{{0,1,0},thermal,!thermal,true},true,slope,out);
    assert(!out.empty() && out.size()%3==0);
    for (const auto& q : out) assert(std::isfinite(q.at.x+q.at.y+q.at.z) && q.color.x>=0 && q.color.x<=1.01f && q.color.z<=1.01f);
    // The camera goes along with them, smoothly, and stops.
    for (float t=0,last=0;t<14;t+=.1f) { const float d=cam::along(t); assert(d>=last && d-last<.8f && d<=24); last=d; }
    assert(cam::along(2)==0 && cam::along(12)==24);
}
// An airfield in front of a hold has a dug-in enemy platoon, the same on the map and in the battle file.
static void checkHeldAirfield(const std::filesystem::path& game) {
    using namespace m1;
    using dynamic::chosen;
    const auto mode=g_cfg.campaignMode;
    const auto was=chosen;
    const auto parsed=g_parsed;
    const int offer=g_board.selectedIdx;
    g_cfg.campaignMode=CAMPAIGN_DYNAMIC;
    dynamic::enemyPlatoons=5;
    std::filesystem::create_directories("held/Game");
    std::filesystem::create_directories("held/World/poland");
    const auto built=game/"mods/populated_worlds/World/poland/objects.txt"; // the stock map has no airfield here
    if (!game.empty() && std::filesystem::exists(built)) {
        std::filesystem::copy_file(game/"World/poland/terrain.dat","held/World/poland/terrain.dat");
        std::filesystem::copy_file(built,"held/World/poland/objects.txt");
    } else assert(WriteTextFile("held/World/poland/objects.txt","TOWN 4 92100 122400\nTOWN 1 90700 124800\n"));
    assert(WriteTextFile("held/World/poland/landmarks.txt","1|airbase|921|1224|Sadkow Airstrip|Test\n"));
    chosen={};
    chosen.valid=true;
    chosen.gx=907; chosen.gz=1248;
    chosen.opKind=2;
    chosen.owner=0;
    chosen.intel=80;
    std::snprintf(chosen.sectorName,sizeof chosen.sectorName,"Radom City");
    g_parsed.world="poland";
    for (int i=0;i<g_board.offerCount;++i) for (int side : {1,-1}) for (int wing : {-60,0,60}) {
        // The enemy comes from the north-east, over the airfield, or from the other side.
        chosen.axisX=int16_t(side*(140+wing)); chosen.axisZ=int16_t(side*(-240+wing));
        CampaignDirectorSelectOffer(i);
        const auto& sel=g_board.offers[g_board.selectedIdx];
        const auto aimed=AimBattle(g_parsed,sel,&chosen,"held");
        BattleLayoutPreview L{};
        assert(ComputeBattleLayout(aimed,sel,g_board.isDefense,&chosen,"held",L) && L.defending);
        const double h=L.blueHdgDeg/57.29577951,fx=-std::sin(h),fz=-std::cos(h);
        if (side*((921-L.blueGridX)*fx+(1224-L.blueGridZ)*fz)<0) continue; // which side the enemy is on is the layout's choice
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","held"));
        const auto text=ReadTextFile(g_cachedRedirect);
        int posts=0;
        for (size_t at=0;(at=text.find("PLATOON: ",at))!=std::string::npos;++at) {
            int pid,x,z,hdg,form,tx,tz,skill,slot;
            assert(std::sscanf(text.c_str()+at,"PLATOON: %d %d %d %d %d %d %d %d %d",&pid,&x,&z,&hdg,&form,&tx,&tz,&skill,&slot)==9);
            if (IsBluePlatoonId(pid)) continue;
            if (slot>=objectives::callsign && slot!=objectives::callsign) continue; // the vehicles of the site itself
            if (slot!=objectives::callsign) {
                // The attack does not start on top of it.
                if (L.line.dugCount && pid!=98) assert(std::hypot(x-L.line.dug[0].x/100,z-L.line.dug[0].z/100)>=3.9);
                continue;
            }
            ++posts;
            const auto& d=L.line.dug[0];
            assert(L.line.dugCount==1 && x==strongpoint::cell(d.x) && z==strongpoint::cell(d.z) && x==tx && z==tz && pid==d.pid);
            assert(std::hypot(x-L.blueGridX,z-L.blueGridZ)>=20);
            const auto& g=L.goals.goals[1];
            const double ring=std::hypot(x-g.gx,z-g.gz);
            assert(ring>=(g.type==objectives::Airfield ? 6 : 3) && ring<=9);
            assert((x-L.blueGridX)*fx+(z-L.blueGridZ)*fz>3 && d.fx*(L.blueGridX-x)+d.fz*(L.blueGridZ-z)>0);
            assert(d.vehicles>=3 && d.bays==d.vehicles && (sel.difficulty==OP_DIFF_EASY ? pid==45 : pid<=42));
            assert(text.compare(text.find('\n',at)+1,26,"LOGIC: LOGIC_MAIN_DEFENSE\r")==0);
        }
        assert(strongpoint::planned.dugCount==L.line.dugCount);
        const auto& site=L.goals.goals[1];
        assert(posts==L.line.dugCount && L.goals.count==2*posts && L.goals.hold==(posts>0) && L.line.friendly);
        assert((posts && site.gx==921)==(side>0));
        char cover[96];
        L.line.describeCover(cover,sizeof cover,80);
        assert((std::strstr(cover,"dug in")!=nullptr)==(posts>0) && (std::strstr(cover,"ahead of your line")!=nullptr)==(posts>0));
        if (side>0) {
            assert(!std::strcmp(site.name,"Sadkow Airstrip") && site.gz==1224 && site.type==objectives::Airfield && site.kind==objectives::Kind::Site);
            assert(L.goals.main()==0 && !std::strcmp(L.goals.goals[0].name,"Radom City") && L.goals.goals[0].gx==L.objGridX);
            std::printf("Hold: start %d,%d heading %d, outpost %d x %d at %.0f,%.0f\n",L.blueGridX,L.blueGridZ,L.blueHdgDeg,
                        L.line.dug[0].vehicles,L.line.dug[0].pid,L.line.dug[0].x/100,L.line.dug[0].z/100);
        }
    }
    // An attack on the same ground has no outpost, and its orders say nothing of one.
    chosen.opKind=0;
    BattleLayoutPreview L{};
    const auto& sel=g_board.offers[g_board.selectedIdx];
    assert(ComputeBattleLayout(AimBattle(g_parsed,sel,&chosen,"held"),sel,g_board.isDefense,&chosen,"held",L));
    assert(L.defending || !L.goals.hold);
    CampaignDirectorSelectOffer(offer);
    g_parsed=parsed;
    chosen=was;
    g_cfg.campaignMode=mode;
    dynamic::enemyPlatoons=0;
    strongpoint::planned={};
}

// Every sector of both wars as a hold, on the real maps: no airfield, SAM site or depot ahead of
// the line stands empty, and the nearest good one is the second objective.
static void checkHoldSites(const std::filesystem::path& game) {
    using namespace m1;
    using dynamic::chosen;
    const auto mods=game/"mods/populated_worlds/World";
    if (game.empty() || !std::filesystem::exists(mods)) return;
    const auto mode=g_cfg.campaignMode;
    const auto was=chosen;
    const auto parsed=g_parsed;
    const int offer=g_board.selectedIdx;
    g_cfg.campaignMode=CAMPAIGN_DYNAMIC;
    dynamic::enemyPlatoons=5;
    std::filesystem::create_directories("sweep/Game");
    for (int theater : {1,4}) {
        const std::string world=theater==1 ? "poland" : "iraq";
        const auto to=std::filesystem::path("sweep/World")/world;
        std::filesystem::create_directories(to);
        for (const char* f : {"terrain.dat","height.dat"}) std::filesystem::copy_file(game/"World"/world/f,to/f);
        int inView=0,bmpView=0,exposed=0,crowded=0,ahead=0;
        int startsInView=0,mostAttached=0,randomHolds=0,randomAllies=0;
        std::vector<double> start; // km from the line to each attacking platoon
        for (const char* f : {"objects.txt","landmarks.txt"}) std::filesystem::copy_file(mods/world/f,to/f);
        g_parsed.world=world;
        dynamic::DynamicCampaignSlot s{};
        s.theaterId=theater;
        dynamic::seedSectors(s.sectors,theater);
        const auto towns=LoadWorldTowns("sweep",world);
        if (theater==1) {
            // From a real battle: the line in front of Radom faces east and Sadkow lies on its left front.
            BattleLayoutPreview L{};
            L.defending=true;
            L.blueGridX=915; L.blueGridZ=1245; L.blueHdgDeg=290;
            L.objGridX=907; L.objGridZ=1248; L.bfGridX=922; L.bfGridZ=1239;
            PlanHoldGoals(L,g_board.offers[1],chosen,"sweep",world);
            assert(L.goals.hold && !std::strcmp(L.goals.goals[1].name,"Sadkow Airstrip") && L.line.dugCount==1);
            std::printf("Radom, line facing east: platoon at %.0f,%.0f\n",L.line.dug[0].x/100,L.line.dug[0].z/100);
            // From another: at Poznan the player shot up the garrison of Krzesiny from the line, 3.7 km away.
            BattleLayoutPreview P{};
            P.defending=true;
            P.blueGridX=752; P.blueGridZ=390; P.blueHdgDeg=267;
            P.objGridX=746; P.objGridZ=393; P.bfGridX=774; P.bfGridZ=391;
            const auto ground=LoadBattleGround("sweep",world,P.bfGridX,P.bfGridZ);
            assert(SeenFromLine(P,ground,767,424));
            PlanHoldGoals(P,g_board.offers[1],chosen,"sweep",world);
            const auto& d=P.line.dug[0];
            std::printf("Poznan: %s, platoon at %.0f,%.0f\n",P.goals.goals[1].name,d.x/100,d.z/100);
            assert(P.goals.hold && !SeenFromLine(P,ground,strongpoint::cell(d.x),strongpoint::cell(d.z)));
        }
        int holds=0,goals=0,manned=0,empty=0,armored=0,wanted=0;
        // The enemy does not always come straight from the next sector: turn the line both ways as well.
        for (int k=0;k<dynamic::kMaxSectors;++k) for (int i=0;i<g_board.offerCount;++i) for (int turn : {0,-50,50}) {
            s.missions[0]={};
            s.missions[0].valid=1;
            s.missions[0].opKind=2;
            s.missions[0].sectorIdx=uint8_t(k);
            s.missions[0].front=s.sectors[k].front;
            chosen=dynamic::missionAt(s,0);
            assert(chosen.valid);
            const double a=turn/57.29577951,ax=chosen.axisX,az=chosen.axisZ;
            chosen.axisX=int16_t(ax*std::cos(a)-az*std::sin(a)); chosen.axisZ=int16_t(ax*std::sin(a)+az*std::cos(a));
            CampaignDirectorSelectOffer(i);
            const auto& sel=g_board.offers[g_board.selectedIdx];
            ApplyRequisitionPresetLocked(holds%2 ? 3 : 0); // every other one leaves the allies to chance
            BattleLayoutPreview L{};
            assert(ComputeBattleLayout(AimBattle(g_parsed,sel,&chosen,"sweep"),sel,g_board.isDefense,&chosen,"sweep",L) && L.defending);
            assert(GenerateEnhancedBattleLocked("Game/battle.txt","sweep"));
            const auto text=ReadTextFile(g_cachedRedirect);
            struct Red { int pid,x,z,slot; };
            std::vector<Red> reds;
            bool truck=false;
            int attached=0;
            const double face=L.blueHdgDeg/57.29577951;
            for (size_t at=0;(at=text.find("PLATOON: ",at))!=std::string::npos;++at) {
                int pid,x,z,h,f,tx,tz,skill,slot;
                assert(std::sscanf(text.c_str()+at,"PLATOON: %d %d %d %d %d %d %d %d %d",&pid,&x,&z,&h,&f,&tx,&tz,&skill,&slot)==9);
                truck|=pid==resupply::platoon;
                attached+=IsBluePlatoonId(pid) && pid && pid!=resupply::platoon && pid!=strongpoint::friendlyRifles;
                if (!IsBluePlatoonId(pid)) reds.push_back({pid,x,z,slot});
                else if (std::hypot(x-L.blueGridX,z-L.blueGridZ)<12) // no ally starts out in front of the line
                    ahead+=-(x-L.blueGridX)*std::sin(face)-(z-L.blueGridZ)*std::cos(face)>1.5;
            }
            ++holds;
            goals+=L.goals.hold;
            const auto approachGround=LoadBattleGround("sweep",world,L.bfGridX,L.bfGridZ);
            for (const auto& r : reds) if ((r.slot<objectives::callsign || (r.slot>=16 && r.slot<20)) && r.pid>=35 && r.pid<=60) {
                startsInView+=SeenFromLine(L,approachGround,r.x,r.z);
                start.push_back(std::hypot(r.x-L.blueGridX,r.z-L.blueGridZ)/10);
                assert(std::abs(r.x-L.bfGridX)<=39 && std::abs(r.z-L.bfGridZ)<=39);
                if (start.back()<3.5) std::printf("  close: %s %s turn %d, %.1f km\n",world.c_str(),chosen.sectorName,turn,start.back());
            }
            assert(truck==L.goals.hold);
            assert(attached<=(sel.difficulty==OP_DIFF_EASY ? 3 : g_board.useStockAllies ? 1 : 2));
            assert(objectives::planned.push==(L.goals.hold && sel.difficulty!=OP_DIFF_EASY));
            mostAttached=std::max(mostAttached,attached);
            if (g_board.useStockAllies) ++randomHolds, randomAllies+=attached;
            if (L.goals.hold) {
                const auto& g=L.goals.goals[1];
                const auto& d=L.line.dug[0];
                assert(std::hypot(d.x/100-g.gx,d.z/100-g.gz)<objectives::radius);
                // No duel from the start: the platoon is out of sight, or at least past the best range of its guns.
                const auto ground=LoadBattleGround("sweep",world,L.bfGridX,L.bfGridZ);
                const double away=std::hypot(d.x/100-L.blueGridX,d.z/100-L.blueGridZ);
                const bool seen=SeenFromLine(L,ground,strongpoint::cell(d.x),strongpoint::cell(d.z));
                exposed+=seen && away<24;
                inView+=seen;
                if (seen && i==1) std::printf("  in view: %s %s turn %d, %s, %.1f km\n",world.c_str(),chosen.sectorName,turn,g.name,away/10);
                for (const auto& r : reds) if (r.slot==objectives::callsign+3) bmpView+=SeenFromLine(L,ground,r.x,r.z);
                for (const auto& r : reds) if (r.slot<objectives::callsign && r.pid!=98)
                    crowded+=std::hypot(r.x-g.gx,r.z-g.gz)<=objectives::radius;
                int own=0,foot=0,bmps=0;
                for (const auto& r : reds) {
                    if (r.slot==objectives::callsign+3) { ++bmps; assert(r.pid==45 && std::hypot(r.x-d.x/100,r.z-d.z/100)>=3.9); }
                    if (r.slot>=objectives::callsign && r.pid==98) ++foot;
                    if (r.slot>=objectives::callsign) { ++own; assert(std::hypot(r.x-g.gx,r.z-g.gz)<objectives::radius); }
                    else if (r.pid!=98) assert(std::hypot(r.x-d.x/100,r.z-d.z/100)>=3.9);
                }
                assert(own==1+foot+bmps+(g.type>=objectives::Sam && g.type<=objectives::Fuel));
                assert(foot==(sel.difficulty==OP_DIFF_HARD ? 2 : 1) && bmps<=(sel.difficulty!=OP_DIFF_EASY));
                armored+=bmps; wanted+=sel.difficulty!=OP_DIFF_EASY;
                if (i==1 && !turn) std::printf("%-7s %-18s 2: %-26s type %d, %.1f km\n",world.c_str(),chosen.sectorName,g.name,g.type,
                                      std::hypot(g.gx-L.blueGridX,g.gz-L.blueGridZ)/10);
            } else if (i==1 && !turn) std::printf("%-7s %-18s nothing ahead\n",world.c_str(),chosen.sectorName);
            for (const auto& t : towns) {
                if (!MilitarySite(t.type) || std::abs(t.gx-L.bfGridX)>36 || std::abs(t.gz-L.bfGridZ)>36) continue;
                // Counted here without the planner's own rule: in the front half, and not right at the start or the sector.
                const double h=L.blueHdgDeg/57.29577951,x=t.gx-L.blueGridX,z=t.gz-L.blueGridZ,away=std::hypot(x,z);
                if (away<15 || -x*std::sin(h)-z*std::cos(h)<away*.2 || std::hypot(t.gx-L.objGridX,t.gz-L.objGridZ)<15) continue;
                bool held=false;
                for (const auto& r : reds) held|=std::hypot(r.x-t.gx,r.z-t.gz)<=objectives::radius;
                ++(held ? manned : empty);
                if (!held) std::printf("  empty: %s %s, difficulty %d, type %d at %d,%d\n",world.c_str(),chosen.sectorName,sel.difficulty,t.type,t.gx,t.gz);
            }
        }
        std::printf("%s: %d holds with random allies, %d allied platoons\n",world.c_str(),randomHolds,randomAllies);
        std::printf("%s: BMPs at %d of %d\n",world.c_str(),armored,wanted);
        std::printf("%s: %d garrisons in view within 2.4 km, %d attackers in the circle, %d allies ahead\n",world.c_str(),exposed,crowded,ahead);
        std::printf("%s: garrison tanks in view from the line at any range: %d of %d, BMPs %d of %d\n",world.c_str(),inView,goals,bmpView,armored);
        assert(inView*15<=goals); // flat desert hides nothing at Basra and Kuwait City
        std::printf("%s: %d of %d attacking platoons start in view of the line\n",world.c_str(),startsInView,int(start.size()));
        std::sort(start.begin(),start.end());
        double sum=0;
        for (double d : start) sum+=d;
        std::printf("%s: %d attacking platoons start at %.1f km, nearest %.1f, 5%% %.1f, median %.1f, 95%% %.1f, farthest %.1f\n",world.c_str(),
                    int(start.size()),sum/start.size(),start.front(),start[start.size()/20],start[start.size()/2],start[start.size()*19/20],start.back());
        assert(exposed*50<=goals && !crowded && !ahead);
        assert(sum/start.size()>3.9 && start[start.size()/20]>3.4);
        assert(!bmpView && armored*2>=wanted); // left out where nothing hides them
        std::printf("%s: %d holds, %d with a second objective, %d sites held, %d empty\n",world.c_str(),holds,goals,manned,empty);
    }
    CampaignDirectorSelectOffer(offer);
    g_parsed=parsed;
    chosen=was;
    g_cfg.campaignMode=mode;
    dynamic::enemyPlatoons=0;
    strongpoint::planned={};
    objectives::planned={};
}

void checkUpdates() {
    using launcher::IsNewerVersion;
    const char* order[] = {"v2.0.2", "v2.0.3-rc.1", "v2.0.3-rc.2", "v2.0.3-rc.10", "v2.0.3", "v2.0.10", "v2.1.0-rc.1", "v2.1.0"};
    for (int a = 0; a < 8; ++a)
        for (int b = 0; b < 8; ++b) assert(IsNewerVersion(order[a], order[b] + 1) == (a > b));
    for (const char* bad : {"", "v", "v3", "v3.0", "v3.0.0-", "v3.0.0-rc", "v3.0.0-rc.", "v3.0.0-rc.1x", "v3.0.0-beta.1", "v3.0.0 ", "v3.0.0/..", "v999999.0.0"})
        assert(!IsNewerVersion(bad, "2.0.2"));

    const std::string site = "https://example.test/releases/";
    auto release = [&](const std::string& tag, bool files = true) {
        std::string s = "{\"tag_name\": \"" + tag + "\", \"assets\": [";
        if (files) s += "{\"browser_download_url\": \"" + site + "download/" + tag + "/M1TP2-Native-Setup-" + tag + ".exe\"},"
                        "{\"browser_download_url\": \"" + site + "download/" + tag + "/SHA256SUMS.txt\"}";
        return s + "], \"body\": \"says \\\"tag_name\\\": \\\"v9.9.9\\\"\"}";
    };
    auto newest = [&](const std::string& json) { return launcher::NewestRelease(json, site); };
    assert(newest(release("v2.0.2")).setupUrl == site + "download/v2.0.2/M1TP2-Native-Setup-v2.0.2.exe");
    // Listed by date, so a late patch to an old version can come first
    const auto r = newest("[" + release("v1.9.9") + "," + release("nightly") + "," + release("v2.0.3-rc.2") + "," + release("v2.0.3-rc.1") + "]");
    assert(r.tag == "v2.0.3-rc.2" && r.setupName == "M1TP2-Native-Setup-v2.0.3-rc.2.exe" && r.pageUrl == site + "tag/v2.0.3-rc.2");
    assert(r.setupUrl == site + "download/v2.0.3-rc.2/" + r.setupName && r.sumsUrl == site + "download/v2.0.3-rc.2/SHA256SUMS.txt");
    assert(newest("[" + release("v2.0.3") + "," + release("v2.0.3-rc.2") + "]").tag == "v2.0.3");
    // Never the files of another release
    assert(newest("[" + release("v2.0.4", false) + "," + release("v2.0.3") + "]").setupUrl.empty());
    assert(newest("[]").tag.empty() && newest("{\"message\": \"Not Found\"}").tag.empty());
}

void checkModFiles() {
    const auto dir = std::filesystem::current_path() / "modfiles_test";
    std::filesystem::create_directories(dir);
    auto put = [&](const char* name, const char* text) { std::ofstream(dir / name, std::ios::binary) << text; };
    auto bad = [&] { return launcher::BrokenModFile(dir.string()); };
    std::filesystem::remove(dir / "ddraw.dll");
    std::filesystem::remove(dir / "m1tp2_recomp.dll");
    assert(bad() == "ddraw.dll");
    put("ddraw.dll", "someone else's wrapper");
    assert(bad() == "ddraw.dll");
    put("ddraw.dll", "MZ..M1TP2_RecompInit..");
    assert(bad() == "m1tp2_recomp.dll");
    put("m1tp2_recomp.dll", "MZ");
    assert(bad().empty());
    std::filesystem::remove_all(dir);
}

void checkSmoothSteps() {
    // No distance is lost at any speed, forwards or back, and a vehicle that stops keeps nothing for later.
    for (int speed : {1, 37, 99, 256, 4321, -1, -37, -4321}) for (int dt : {1, 2, 3}) {
        int left=0; int64_t moved=0;
        for (int i=0;i<1000;++i) moved+=m1::driving::wholeStep(speed,dt,left);
        assert(moved==int64_t(speed)*dt*10);
        assert(!left);
        m1::driving::wholeStep(speed,dt,left);
        assert(!m1::driving::wholeStep(0,dt,left) && !left);
    }
    // A held machine gun keeps its rate at any frame rate, and a pause does not save up rounds.
    for (double fps : {30., 60., 100., 144.}) for (double rate : {m1::kCoaxRate, m1::kRoofRate}) {
        m1::FullAuto gun;
        int rounds=0;
        const auto hold=[&](int from,int to) { for (int i=int(from*fps);i<int(to*fps);++i) rounds+=gun.fires(uint32_t(i*100/fps),rate); };
        hold(100,160);
        assert(std::abs(rounds-rate)<=1);
        rounds=0;
        hold(200,206);
        assert(std::abs(rounds-rate/10)<=1);
        assert(gun.fires(5,rate) && !gun.fires(6,rate)); // the clock starts over with a new battle
    }
    // The hands holding the binoculars: under a mil standing, about two at most, and slow enough to follow.
    float still=0, fast=0, rate=0, px=0, py=0;
    for (int i=0;i<60000;++i) {
        float x, y;
        m1::BinocularWander(i*.01f,0,x,y); still=std::max(still,std::hypot(x,y));
        m1::BinocularWander(i*.01f,40,x,y); fast=std::max(fast,std::hypot(x,y));
        if (i) rate=std::max(rate,std::hypot(x-px,y-py)*100);
        px=x; py=y;
    }
    m1::SteadyView view; // a tank crossing broken ground: the picture stays put, turns with the mouse and follows a long climb
    view.step(1,2,10,0,.01f); assert(view.pitch==1);
    for (int i=0;i<500;++i) view.step(1,i%100<50 ? 6.f : -6.f,8,0,.01f);
    assert(view.pitch==1 && view.lean<1.6f);
    view.step(1,0,0,2,.01f); assert(view.pitch==3);
    for (int i=0;i<500;++i) view.step(1,20,0,0,.01f);
    assert(view.pitch>9.5f && view.pitch<10.5f);
    assert(still>.2f && still<.6f && fast>still && fast<2.2f && rate<8);
    assert(m1::lookStep(true,1)<m1::lookStep(false,1)/4 && m1::lookStep(true,2)==2*m1::lookStep(true,1));
    float dx, dy; // the dial: up is ahead, and what is turned left shows on the left
    m1::LookDialPoint(0,10,0,dx,dy); assert(std::abs(dx)<.01f && std::abs(dy+10)<.01f);
    m1::LookDialPoint(0,0,10,dx,dy); assert(std::abs(dx-10)<.01f && std::abs(dy)<.01f);
    m1::LookDialPoint(1.5707963f,10,0,dx,dy); assert(std::abs(dx+10)<.01f && std::abs(dy)<.01f);
    m1::LookDialPoint(1.5707963f,0,10,dx,dy); assert(std::abs(dx)<.01f && std::abs(dy+10)<.01f);
    assert(m1::BinocularRadius(427)==400 && m1::BinocularRadius(573)==400 && m1::BinocularRadius(320)<320);
    assert(m1::InBinoculars(0,0,427) && m1::InBinoculars(300,180,427) && !m1::InBinoculars(390,0,427) && !m1::InBinoculars(300,0,320));
}
void checkRanging() {
    using namespace m1::combat_ai;
    Ranging gun;
    gun.lay(7,1000,1200,0);
    assert(gun.error(0)==1.f && gun.error(1)==1.f);
    float last=gun.error(0);
    for (int t=1800;t<6000;t+=800) { // a parked target: every round is laid better than the one before, up to a point
        gun.fired(t-800);
        gun.lay(7,t,1200,0);
        assert(gun.error(0)<last && gun.error(0)<gun.error(1));
        last=gun.error(0);
    }
    assert(last>.5f && last<.6f && gun.rounds==6);
    Ranging moving=gun;
    moving.lay(7,6800,1200,100);
    assert(moving.error(0)>last+.1f && moving.error(0)<.95f);
    Ranging closing=gun;
    closing.lay(7,6800,1080,0); // driving straight in keeps what it has learned
    assert(closing.error(0)==last && closing.error(0,8)<last && closing.error(0,8)>.35f);
    Ranging other=gun; other.lay(8,6800,1200,0); assert(other.learned==0 && !other.rounds);
    gun.lay(7,20000,1200,0); assert(gun.learned==0);
    assert(closing.error(0,8,true)==last);
    NightSpotContext dark; dark.lowVisFactor=1; dark.observerIsOpfor=true; dark.distM=1300;
    assert(OpforNightSpotChance(dark)==0);
    dark.thermalM=ThermalReachM(27); assert(OpforNightSpotChance(dark)==1);
    dark.distM=1900; assert(OpforNightSpotChance(dark)==0);
    dark.targetJustFired=true; assert(OpforNightSpotChance(dark)>0);
    dark.thermalM=ThermalReachM(68); dark.distM=3300; assert(OpforNightSpotChance(dark)>0);
    assert(!ThermalReachM(28) && !ThermalReachM(30));
    assert(closing.error(0,2.9f)-closing.error(0,3.1f)<.02f); // no step where he starts to roll
    assert(TankGun(38) && TankGun(39) && TankGun(40) && TankGun(22) && !TankGun(18) && !TankGun(49));
    // A newer tank of the same class aims better, by day and more so at night.
    auto spread=[](int unit,float range,float cross=0) { return VehicleFcsAimJitter({unit,1,0,range,0,cross,0}).yawHalfDeg; };
    for (float range:{800.f,2000.f}) assert(spread(0,range)<spread(27,range) && spread(27,range)<spread(28,range) &&
        spread(28,range)<spread(29,range) && spread(29,range)<spread(30,range));
    assert(NightSightError(27)<NightSightError(28) && NightSightError(28)<NightSightError(29) && NightSightError(29)==NightSightError(30));
    // Twice as far is not twice the angle, and a crossing tank is no harder to follow far away.
    assert(spread(30,2400)<spread(30,1200)*1.6f && spread(30,2400)>spread(30,1200));
    assert(spread(30,2400,18)-spread(30,2400)<spread(30,1200,18)-spread(30,1200));
    int stray=0;
    for (uint32_t id=1;id<=10000;++id) stray+=StrayMissileM(18,id)!=0;
    assert(stray>900 && stray<1100 && StrayMissileM(18,77)==StrayMissileM(15,77));
    for (uint32_t id=1;id<=100;++id) assert(!StrayMissileM(17,id)); // the helicopters' missiles are not affected
}

void checkAirDefense() {
    using namespace m1::combat_ai;
    for (int unit : {8,24,26,40,41,49,50}) assert(IsAirDefense(unit) && AirDefenseScan(unit)<=170);
    for (int unit : {0,1,27,32,55,71}) assert(!IsAirDefense(unit));
    assert(HasAirRadar(40) && !HasAirRadar(49) && AirDefenseScan(40)<AirDefenseScan(8));
    assert(AirDefenseScan(40)==130 && AirDefenseScan(8)==170); // retain the blue crews' timing on Holds
    assert(AirDefenseScan(40,true)==210 && AirDefenseScan(49,true)==310);
    for (int weapon : {3,4,2,22}) assert(!SamHitPercent(weapon));
    assert(!FlarePercent(54) && !FlarePercent(20) && FlarePercent(8)<FlarePercent(19));
    assert(RadarSam(54) && RadarSam(20) && !RadarSam(19) && !RadarSam(8));
    assert(!BreakPenalty(true,30,10,true) && !BreakPenalty(false,6,0,true));
    assert(BreakPenalty(true,30,70,false)>BreakPenalty(true,100,70,false));
    assert(BreakPenalty(false,6,12,true)>BreakPenalty(false,6,12,false));
    for (int weapon : {8,19,20,21,54}) {                      // ids run up by a few, with the PC in the top byte
        int home=0, evaded=0;
        for (unsigned i=0;i<4000;++i) {
            const auto id=0x01000000u+i*3;
            home+=SamGoesHome(id,weapon);
            const bool hit=SamGoesHome(id,weapon,BreakPenalty(true,30,70,RadarSam(weapon)));
            assert(!hit || SamGoesHome(id,weapon)); // same roll throughout the break
            evaded+=hit;
        }
        assert(std::abs(home/40-SamHitPercent(weapon))<=4);
        assert(evaded>0 && evaded<home/2);
    }
    FcsAimContext sky{41,1,0,2000.f,0.f,20.f,1.f}, tank=sky;
    sky.atAircraft=true;
    assert(VehicleFcsAimJitter(sky).yawHalfDeg<VehicleFcsAimJitter(tank).yawHalfDeg*.5f);
}
void checkHelicopters() {
    using namespace m1::helicopter;
    assert(firingRange(5000,6000)==5000);
    assert(firingRange(2000,6000)>4500 && firingRange(7000,6000)<5500);
    assert(firingRange(5000,3000)>2400 && firingRange(5000,3000)<3000);
    {
        using namespace m1::combat_ai;
        ShooterContext crew{};
        crew.isMoving=crew.isHelo=crew.apache=true;
        crew.dist=2000*256;
        TargetArmorInfo target{};
        target.flags=0x1000;
        WeaponCandidate rack[]={{3,200*256,6000*256,0,0,1200,120,3,0x1000,1},
                                {9,0,3000*256,100,80,0,50,0,0x1000,30}};
        assert(ChooseBestWeapon(crew,target,rack,2)==3);
        crew.apache=false;
        assert(ChooseBestWeapon(crew,target,rack,2)==9);
        crew.apache=true;
        rack[0].ammo=0;
        assert(ChooseBestWeapon(crew,target,rack,2)==9);
        rack[0].ammo=1;
        rack[0].id=rack[0].guidance=4;
        assert(ChooseBestWeapon(crew,target,rack,2)==4);
        crew.dist=150*256;
        assert(ChooseBestWeapon(crew,target,rack,2)==9); // too close for a Hellfire
    }
    for (float angle = 0; angle < 6.28f; angle += .1f) {
        const Point centre{90000,96000};
        const Point line{centre.x+3500*std::sin(angle),centre.z+3500*std::cos(angle)};
        const auto e=entry(centre,line,centre);
        for (float side : {-220.f,0.f,220.f}) {
            const Point ship{e.lead.x+side*e.across.x,e.lead.z+side*e.across.z};
            assert(std::max(std::abs(ship.x-centre.x),std::abs(ship.z-centre.z))==4800);
            assert(apart(ship,line)>=5000 && apart(ship,centre)>apart(line,centre));
        }
    }
    Pilot p;
    p.afterShot=true;
    assert(!p.masking(100,true) && !p.masking(1600,true));
    assert(p.masking(1700,false) && p.masking(2249,false) && !p.masking(2250,false));
    const Point start{0,0}, away{6000,0}, wp{0,5000}, next{0,8000};
    assert(!p.order(away,away,start) && !p.onWay);              // where the battle puts it, it may hunt at once
    assert(!p.order(away,away,start));
    assert(p.takes(start,{0,5000},1000,false) && !p.takes(start,{-3000,0},1000,false)); // 8 km around its point, or in reach
    assert(p.order(wp,next,start) && p.onWay);                // a new order comes first
    assert(!p.takes({0,500},{0,1000},5000,true));             // and nothing stops it for the first kilometre
    assert(p.takes({0,1100},{0,2000},5000,true) && !p.takes({0,1100},{0,9000},5000,true));
    assert(!p.moveOn({0,1100},100) && !p.moveOn({0,1100},100+kFight-1) && p.moveOn({0,1100},100+kFight));
    assert(!p.takes({0,1200},{0,2000},5000,true));            // it covers ground again
    assert(!p.order(wp,next,{0,3000}) && p.onWay);
    assert(!p.order(next,next,{0,5000}) && p.onWay);          // the next waypoint breaks off nothing
    p.onWay=false;
    assert(p.takes({0,8000},{3500,8000},100,true) && !p.takes({0,8000},{4500,8000},100,true));
    assert(!p.order({20,8000},{20,8000},{0,8000}));           // the same place
    for (float d : {500.f,1500.f,4000.f,9000.f}) for (int side : {-1,1}) {
        const Point prey{100,200}, from{100+d,200}, to=hunt(from,prey,side,8000);
        assert(apart(to,prey)<=std::min(d,kStandoff)+1 && apart(to,prey)>=std::min(d,kClosest)-1);
    }
}

// The enemy's attack helicopters keep their distance and move after every shot.
static void checkGunships() {
    using namespace m1::gunship;
    for (float reach : {3000.f,6000.f}) {
        const auto r=ring(reach);
        assert(r.x>=1500 && r.x<r.z && r.z<reach);
    }
    Site here{{0,0},false,25,20,0};
    auto aside=here; aside.travel=700; aside.turn=.65f;
    assert(score(aside,false)>score(here,false) && score(aside,true)>score(here,true)+30);
    auto hidden=aside; hidden.masked=true;
    assert(score(hidden,false)>score(aside,false));
    auto crowded=aside; crowded.fromMate=200;
    auto defended=aside; defended.airDefense=1500;
    assert(score(crowded,false)<score(aside,false) && score(defended,false)<score(aside,false));
    auto front=aside; front.hullOff=0;
    auto flank=aside; flank.hullOff=1.6f;
    assert(score(flank,false)>score(front,false)+20);
    auto together=aside; together.cross=.1f;
    auto crossfire=aside; crossfire.cross=1.4f;
    assert(score(crossfire,false)>score(together,false)+20);
    // The team lands behind the target or beside its way, not in front of it.
    Drop ahead; ahead.travel=5000;
    auto rear=ahead; rear.travel=9000; rear.behind=2; rear.flank=2;
    auto side=ahead; side.beside=1;
    auto far_=side; far_.walk=200;
    assert(score(rear)>score(ahead)+30 && score(side)>score(ahead)+30 && score(far_)<score(side));
    // From any side to any other it goes around the target, never over it.
    const Point prey{500,-300};
    for (int from=0;from<360;from+=15) for (int turn=-86;turn<=86;turn+=43) {
        const float a=from*.0174532925f,b=(from+turn)*.0174532925f;
        Point at{prey.x+2700*std::sin(a),prey.z+2700*std::cos(a)};
        const Point to{prey.x+1840*std::sin(b),prey.z+1840*std::cos(b)};
        float closest=1e9f;
        int steps=0;
        for (;steps<400 && apart(at,to)>60;++steps) {
            const auto way=heading(at,to,prey,kNever+250);
            const float d=std::max(apart(at,way),1.f);
            at={at.x+(way.x-at.x)/d*std::min(d,30.f),at.z+(way.z-at.z)/d*std::min(d,30.f)};
            closest=std::min(closest,apart(at,prey));
        }
        assert(steps<400 && closest>kNever);
    }
    const auto distant=hurry({0,0},{0,1000},1000);
    assert(distant.x==0 && distant.z>1000 && hurry({0,0},{0,150},150).z==150);
    for (int t=0;t<5000;t+=10) assert(std::abs(weave(t,0x01000004,55))<=55.01f);
    assert(runsIn(false,false,true,true,99) && !runsIn(true,true,false,false,0));       // out of missiles: rockets
    assert(!runsIn(true,false,true,true,0) && !runsIn(true,true,true,true,0));          // with missiles & tanks around: stay at standoff
    assert(runsIn(true,false,true,false,99) && runsIn(true,true,true,false,50) && !runsIn(true,true,true,false,80)); // soft target, no tanks
    assert(ownPoint(40,0,0,0) && !ownPoint(70,0,0,0) && !ownPoint(40,0,-20,0) && ownPoint(40,0,20,0) && ownPoint(40,20,0,0)); // zero looks along -z
    assert(darkReach(.55f) == 4000 && darkReach(1) == 3400);
}

// Ours usually notice another aircraft first, busy or not. The enemy still has a chance.
static void checkAirSight() {
    using namespace m1::helicopter;
    const auto first=[](bool blueBusy,bool redBusy,float dark) {
        int n=0;
        for (int a=0;a<100;++a) for (int b=0;b<100;++b)
            n+=airSight(true,blueBusy,dark,false,a).notice<airSight(false,redBusy,dark,true,b).notice;
        return n/100;
    };
    assert(first(false,false,0)>75 && first(false,false,0)<98);
    assert(first(true,false,0)>55 && first(true,false,0)<first(false,false,0));
    assert(first(true,true,0)>90 && first(true,false,1)>first(true,false,0));
    for (int i=0;i<16;++i) {
        const bool busy=i&1,thermal=i&2; const float dark=i&4 ? 1.f : 0.f; const int roll=i&8 ? 99 : 0;
        const auto blue=airSight(true,busy,dark,thermal,roll), red=airSight(false,busy,dark,thermal,roll);
        assert(blue.range>red.range && blue.halfView>red.halfView && blue.notice<red.notice && red.range>1500);
    }
    Sighting s;
    s.view(1000); assert(s.since==1000);
    s.noticed=true; s.view(1300); assert(s.since==1000 && s.noticed);
    s.view(1800); assert(s.since==1800 && !s.noticed); // lost for a while
    Lock l;
    assert(!l.track(7,100) && !l.track(7,150) && l.track(7,200) && !l.track(8,220) && !l.track(0,400));
}

// Crews notice rounds that come close, and what they do about it.
static void checkUnderFire() {
    using namespace m1;
    assert(threat::passes(0,-2000,0,3000)<.01f && threat::passes(0,2000,0,3000)<0);           // ahead, behind
    assert(std::abs(threat::passes(12,-2000,0,3000)-12)<.01f && threat::passes(0,-3500,0,3000)<0);
    assert(threat::passes(-1000,-1000,.78539816339,3000)<.01f);                              // positive yaw turns to -x
    threat::Alarm a;
    assert(!a.within(1000,50));
    a.add(7,1,2,false,100); a.add(7,1,2,true,600);
    assert(a.count==2 && a.hit && a.within(100,700) && !a.within(100,800));
    a.add(8,1,2,false,600+threat::Alarm::spell+1);
    assert(a.count==1 && !a.hit && a.shooter==8);
    threat::Burst b;
    int heard=0;
    for (int i=0;i<24;++i) heard+=b.add(1000+17*i);       // held on the target, six hits a second
    assert(heard==1);                                     // and not again for half a minute
    for (int i=0;i<8;++i) heard+=b.add(4200+17*i);
    assert(heard==2);
    b={};
    for (int i=0;i<24;++i) assert(!b.add(5000+100*i));    // a stray hit now and then
    b={}; for (int i=0;i<7;++i) assert(!b.add(9000+i));
    b={}; for (int i=0;i<16;++i) assert(!b.add(12000+7*i)); // the player's coax at full rate needs as long
    assert(!b.add(100) && b.count==1);                    // the clock starts over with a new battle

    using namespace evasion;
    Situation s;
    assert(decide(s)==Act::None);
    s.sinceShot=10; s.shots=1;
    assert(decide(s)==Act::Shift);                       // halted, cannot answer, nowhere to hide
    s.cover=true; assert(decide(s)==Act::Cover);
    s.answers=true; assert(decide(s)==Act::None);        // fights from where it is
    s.shots=2; assert(decide(s)==Act::Shift);            // until they have its range
    s.advancing=true; s.answers=false; assert(decide(s)==Act::Cover);
    s.cover=false; assert(decide(s)==Act::Weave);
    s.answers=true; s.sinceShot=700; assert(decide(s)==Act::None);
    s.answers=false; s.sinceShot=kNerve+1; assert(decide(s)==Act::None);
    s.sinceShot=10; s.dugIn=true; assert(decide(s)==Act::None);
    // The player's driver after Auto Drive: gone at the first round, whatever the gunner can do.
    s={}; assert(decideAuto(s)==Act::None);
    s.sinceShot=10; s.shots=1; s.answers=true; assert(decideAuto(s)==Act::Shift);
    s.cover=true; assert(decideAuto(s)==Act::Cover);
    s.advancing=true; assert(decideAuto(s)==Act::Weave);
    s.answers=false; assert(decideAuto(s)==Act::Cover);
    s.distant=true; assert(decideAuto(s)==Act::Face); s.distant=false;
    s.sinceShot=kQuiet+1; assert(decideAuto(s)==Act::None);
    s.distant=true; assert(decideAuto(s)==Act::Face); // seen, and not shooting
    { // Far off he halts with the front to them, unless one is close or they stand too far apart for the front armor.
        evasion::Point to;
        const evasion::Point me{0,0},afar[]={{-500,-3000},{500,-3000},{0,-2400},{3000,0}};
        assert(!faceThem(me,afar,0,false,to));
        assert(faceThem(me,afar,2,false,to) && std::abs(to.x)<1 && to.z<-2000);
        assert(!faceThem(me,afar,3,false,to) && faceThem(me,afar,3,true,to)); // 2400 m: goes on, does not begin
        const evasion::Point apart[]={afar[0],afar[3]};
        assert(!faceThem(me,apart,2,false,to));
    }
    { // In the open he stays around his post, never drives at them for long and never far to a side.
        const evasion::Point post{0,0}, foe{0,-800};
        evasion::Point me=post;
        bool back=false; float side=1, closest=1e9f, widest=0;
        for (int i=0;i<60;++i) {
            side=-side;
            const bool was=back;
            const auto to=dodge(me,post,foe,side,back);
            assert(evasion::apart(me,to)<45.7f && (to.z>me.z)==back && (i==0 || was!=back || std::abs(to.z)<120));
            me=to; closest=std::min(closest,evasion::apart(me,foe)); widest=std::max(widest,evasion::apart(me,post));
        }
        assert(closest>680 && widest<120);
        bool reverse=false;
        dodge({0,-660},{0,-660},foe,1,reverse); assert(reverse); // too close already
        const auto step=backTo({0,0},{0,100});
        assert(std::abs(step.z-kBackStep)<.01f && backTo({0,0},{0,20}).z==20);
    }
    {
        // On a push in the dark it neither halts to answer nor hides.
        evasion::Situation s;
        s.rush = s.advancing = true;
        assert(evasion::decide(s) == evasion::Act::Weave);
        s.shots = 3; s.sinceShot = 10; s.cover = true;
        assert(evasion::decide(s) == evasion::Act::Weave);
        s.rush = false;
        assert(evasion::decide(s) == evasion::Act::Cover);
        s.rush = true; s.advancing = false; s.dugIn = true;
        assert(evasion::decide(s) == evasion::Act::None);
    }
    assert(combat_ai::AllyNightSpotChance(2800,false,false)==1 && combat_ai::AllyNightSpotChance(4000,false,false)==0 &&
           combat_ai::AllyNightSpotChance(3100,false,false)>.4f && combat_ai::AllyNightSpotChance(3100,true,false)==1);
    assert(combat_ai::HitChance(1200,.025f,.018f)>.98f && combat_ai::HitChance(3000,.072f,.05f)<.2f);
    assert(combat_ai::KeepsRound(3000,4000,false,99999));    // hardly better: no reload for it
    assert(combat_ai::KeepsRound(3000,6000,true,2000) && !combat_ai::KeepsRound(3000,6000,true,3500));
    assert(!combat_ai::KeepsRound(3000,6000,false,2000) && !combat_ai::KeepsRound(0,6000,true,100)); // useless round
    assert(!combat_ai::KeepsRound(3000,6000,true,100,22,25) && combat_ai::KeepsRound(3000,6000,true,9999,25,22)); // to STAFF and no way back
    assert(combat_ai::WorthFiring(.4f,false) && !combat_ai::WorthFiring(.2f,false) && combat_ai::WorthFiring(.2f,true));
    assert(combat_ai::ThermalAimError(1200,true)==0 && combat_ai::ThermalAimError(3000,true)>combat_ai::ThermalAimError(3000,false));
    assert(combat_ai::LineMeets(0,0,1000,0,500,20,35) && !combat_ai::LineMeets(0,0,1000,0,500,50,35) && !combat_ai::LineMeets(0,0,1000,0,1100,0,35));
    // ATGM carriers hold cover instead of charging, and wrecks block LOS for cover checks.
    assert(evasion::atgmCarrier(31) && evasion::atgmCarrier(32) && evasion::atgmCarrier(33) && evasion::atgmCarrier(38));
    assert(!evasion::atgmCarrier(28) && !evasion::atgmCarrier(29) && !evasion::atgmCarrier(39));
    {
        const evasion::Point wrecks[] = {{50, 0}, {200, 30}};
        assert(evasion::blockedByWreck({0, 0}, {80, 1}, wrecks, 2));
        assert(!evasion::blockedByWreck({0, 0}, {80, 20}, wrecks, 2));
        assert(!evasion::blockedByWreck({48, 0}, {80, 0}, wrecks, 2)); // too close to shooter
        assert(!evasion::blockedByWreck({0, 0}, {48, 0}, wrecks, 2));  // too close to cover point
    }
    // A weave always closes in on the objective.
    evasion::Point at{0,0};
    const evasion::Point goal{800,-1500};
    for (int i=0;i<60 && evasion::apart(at,goal)>70;++i) {
        const float before=evasion::apart(at,goal);
        at=leg(at,goal,i%2 ? 40.f : -40.f,70);
        assert(evasion::apart(at,goal)<before-20);
    }
    assert(evasion::apart(at,goal)<=70);
}

// Every mission kind finds its own offer on either board, and a Hold follows the campaign's difficulty.
static void checkMissionOffers() {
    using namespace m1;
    const auto saved=fixture;
    const auto parsed=ReadTextFile("Game/battle.txt");
    bool boards[2]{};
    for (int difficulty:{0,1,2}) for (int battles:{0,8}) {
        fixture.difficulty=difficulty;
        fixture.totalBattles=fixture.wins=battles;
        auto& ts=g_theaterStore.SyncForCampaign(fixture);
        ts.lastDefenseBattle=0;
        auto text=parsed;
        if (!battles) { // the stock battle is a defense, turn it into an attack
            const auto at=text.find("OBJECTIVE: RED");
            text.erase(at,text.find('\n',at)-at+1);
        }
        assert(WriteTextFile("Game/battle.txt",text) && PrepareBoardLocked("Game/battle.txt","."));
        boards[g_board.isDefense]=true;
        dynamic::DynamicMission m{};
        for (int before=0;before<g_board.offerCount;++before) {
            g_board.selectedIdx=before; // whatever was picked last
            auto offer=[&](int kind) -> const DirectorOpOffer& {
                m.opKind=uint8_t(kind);
                return g_board.offers[campaign_ui::matchDirectorOffer(g_board,m)];
            };
            assert(offer(2).opKind==6 && offer(2).difficulty==OP_DIFF_HARD-difficulty);
            for (int kind:{0,3}) assert(offer(kind).opKind>=3 && offer(kind).opKind<=5 && offer(kind).difficulty==OP_DIFF_HARD);
            assert(offer(1).difficulty==OP_DIFF_MEDIUM && (offer(1).opKind==1 || offer(1).opKind==2 || offer(1).opKind==7));
        }
    }
    assert(boards[0] && boards[1]);
    g_cfg.campaignMode=CAMPAIGN_ORIGINAL; // the stock modes keep their boards
    fixture.totalBattles=fixture.wins=8;
    assert(WriteTextFile("Game/battle.txt",parsed) && PrepareBoardLocked("Game/battle.txt","."));
    assert(g_board.offers[0].opKind==9 && g_board.offers[2].difficulty==OP_DIFF_HARD);
    g_cfg.campaignMode=CAMPAIGN_DYNAMIC;
    fixture=saved;
    std::printf("Mission kinds and their offers OK\n");
}
// Short of fuel the enemy unit fights in older tanks, and still pays with its own.
static void checkFuelShortage() {
    using namespace m1;
    dynamic::enemyPlatoons=3;
    int pids[8]{},counts[8]{},own[8]{};
    assert(PlanEnemyPlatoons(0,3,pids,counts,false,nullptr,0,-1,own)==3 && pids[0]==39 && own[0]==39);
    assert(PlanEnemyPlatoons(0,3,pids,counts,true,nullptr,0,-1,own)==3);
    assert(pids[0]==41 && own[0]==39 && pids[1]==45 && own[1]==45 && counts[0]==4);
    auto& ts=g_theaterStore.SyncForCampaign(fixture);
    for (int turns:{0,2}) {
        ts.fuelDegradedTurns=turns;
        assert(PrepareBoardLocked("Game/battle.txt","."));
        CampaignDirectorSelectOffer(0);
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        const auto battle=ReadTextFile(g_cachedRedirect);
        // The first platoon of the unit. Garrisons and reserves have their own rules.
        int first=0;
        assert(std::sscanf(battle.c_str()+battle.find("PLATOON:",battle.find("PLATOON: 0 ")+1),"PLATOON: %d",&first)==1);
        assert(first==(turns ? 41 : 39));
        const auto lost=g_groundManifest.deployed(dynamic::Side::Red);
        assert(lost.counts[29]==8 && lost.counts[32]==3 && !lost.counts[30]);
        // The wrecks on the field are T-72M1s, the unit loses its T-72B1s.
        g_groundManifest.recordDeath(dynamic::Side::Red,0,turns ? 30 : 29);
        assert(g_groundManifest.redRoster.counts[29]==1 && g_groundManifest.redRoster.total()==1);
    }
    ts.fuelDegradedTurns=0;
    dynamic::enemyPlatoons=0;
    std::printf("Fuel shortage and older tanks OK\n");
}
// The outpost on a Hold is paid from what the attacking unit has.
static void checkOutpostLosses() {
    using namespace m1::dynamic;
    for (int theater:{0,1,2,3,4}) {
        Formation oob[kMaxFormations]{};
        seedOrderOfBattle(oob,theater,1);
        for (auto& f:oob) {
            if (!f.valid || f.side!=uint8_t(Side::Red)) continue;
            for (int unit:{30,32}) { // T-72M1s, or BMP-2s on Easy
                const int pool=outpostPool(f,{},unit);
                if (pool<0) continue;
                BattleManifest manifest{};
                manifest.add(Side::Red,23,unit==30 ? 41 : 45,true,0,pool);
                for (int i=0;i<4;++i) manifest.recordDeath(Side::Red,23,unit);
                auto hit=f;
                assert(applyLosses(hit,manifest.redRoster,false,1).removed==(unit==30 ? 4 : 3));
            }
        }
    }
    Formation f{};
    f.valid=1; f.side=uint8_t(Side::Red);
    f.setPool(0,27,9); f.setPool(1,28,6); f.setPool(2,33,2); f.setPool(3,39,4);
    BattleLoss attacking{};
    attacking.add(27,9);
    assert(outpostPool(f,attacking,30)==28 && outpostPool(f,attacking,32)==33 && outpostPool(f,attacking,39)==-1);
    attacking.add(28,6);
    assert(outpostPool(f,attacking,30)>=27); // the whole unit attacks: still its tanks
    // The stock front stays clear of both ends, where the 1998 campaign would stop.
    for (int nodes:{3,12,40}) for (int node=-2;node<nodes+2;++node) {
        const int kept=nodeInPlay(node,nodes);
        assert(kept>=1 && kept<=nodes-2 && (node<1 || node>nodes-2 || kept==node));
    }
    std::printf("Outpost losses and front ends OK\n");
}
static void checkRepairStore() {
    using m1::damage::Repairs; using m1::damage::RepairStore;
    const char* path="repairs-test.bin";
    auto put=[&](const void* data,size_t bytes) {
        FILE* f=std::fopen(path,"wb");
        assert(f && std::fwrite(data,1,bytes,f)==bytes && !std::fclose(f));
    };
    Repairs old{0x314d4445,23,4,2,90};
    old.rest[1]=5; old.wait[2]=24;
    RepairStore all;
    for (size_t bytes:{Repairs::legacySize(),Repairs::olderSize(),sizeof(Repairs)}) { // files of older versions
        put(&old,bytes);
        assert(all.read(path) && all.used==1 && all.find(23) && all.find(23)->matches(23,4,2,95) && !all.find(24));
        assert(all.find(23)->rest[1]==(bytes>Repairs::legacySize() ? 5 : 0));
        assert(all.find(23)->wait[2]==(bytes==sizeof(Repairs) ? 24 : 0));
    }
    // A second commander's battle leaves the first one's tanks alone.
    all.put({0x314d4445,77,1,0,3});
    FILE* f=std::fopen(path,"wb");
    assert(f && all.write(f) && !std::fclose(f));
    assert(all.read(path) && all.used==2 && all.slot[0].campaign==77 && all.find(23)->wait[2]==24);
    old.hours=99;
    all.put(old);
    assert(all.used==2 && all.slot[0].campaign==23 && all.slot[0].hours==99 && all.find(77)->hours==3);
    for (uint32_t k=100;k<107;++k) all.put({0x314d4445,k,1,0,1});
    assert(all.used==8 && all.find(23) && !all.find(77)); // the one not played longest makes room
    f=std::fopen(path,"wb");
    assert(f && all.write(f) && !std::fclose(f) && all.read(path) && all.used==8);
    put("nonsense",8);
    assert(!all.read(path) && !all.used && !all.find(23));
    std::printf("Repair records per campaign OK\n");
}
static void checkNewWar() {
    using namespace m1;
    CampaignSnapshot snap{};
    snap.valid=true; snap.theaterId=1; snap.difficulty=1; snap.repairKey=9;
    snap.wins=20; snap.losses=5; snap.totalBattles=25; snap.elapsedHours=300;
    TheaterStateStore store{};
    auto& ts=store.SyncForCampaign(snap);
    ts.iadsStatus=IADS_SUPPRESSED; ts.iadsTurns=ts.fuelDegradedTurns=ts.airbaseControlTurns=2;
    ts.MarkSiteCleared(500,500,6,4);
    ts.wing.helicopters=0;
    ts.Restart(snap);
    assert(!ts.iadsTurns && !ts.fuelDegradedTurns && !ts.airbaseControlTurns && !ts.clearedCount);
    assert(ts.wing.helicopters==AirWing{}.helicopters);
    assert(&store.SyncForCampaign(snap)==&ts && !ts.DefenseReason(snap,false,false)); // no old grudge
    std::printf("New war starts over OK\n");
}

// What the crew says about its losses, and T-80U crews that look for muzzle flashes at night.
static void crewLossAndFlashes() {
    using namespace m1::crew_loss;
    const auto says = [](int before, int now, const char* first, int count) {
        const auto c = calls(before, now, false);
        assert(c.count == count && (!count || !std::strcmp(c.call[0].clip, first)));
    };
    says(C|G|D|L, C|D|L, "gunner_down.wav", 2);  // and "I've got the gun!"
    says(C|D|L, D|L, "turret_dead.wav", 1);      // now the turret is stuck
    says(C|G|D|L, L, "", 0);                     // the loader has no such line
    says(C|G|D|L, G|D|L, "tc_hit.wav", 1);
    says(C|G|D|L, C, "gunner_down.wav", 4);      // not more than there is room for
    m1::combat_ai::NightSpotContext ai;
    ai.lowVisFactor = 1;
    ai.observerIsOpfor = ai.targetJustFired = true;
    ai.distM = 2400;
    const float before = m1::combat_ai::OpforNightSpotChance(ai);
    ai.flashHunter = true;
    assert(before == 0 && m1::combat_ai::OpforNightSpotChance(ai) > .25f);
    ai.distM = 2600;
    assert(m1::combat_ai::OpforNightSpotChance(ai) == 0);
}

int main(int argc,char** argv) {
    crewLossAndFlashes();
    using namespace m1;
    namespace fs=std::filesystem;
    // The optional argument is a read-only game directory for a real Poland fixture.
    checkVehicleShapes();
    checkBailout();
    checkSmoke();
    checkLoadout();
    checkAirDefense();
    checkRanging();
    checkSmoothSteps();
    checkOutpostLosses();
    checkNewWar();
    checkUpdates();
    checkModFiles();
    checkHelicopters();
    checkGunships();
    checkUnderFire();
    checkAirSight();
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
    // Moving an airfield template to a depot must not award airbase control.
    DirectorOpOffer assault{};
    assault.difficulty = OP_DIFF_HARD;
    assault.opKind = 3;
    dynamic::ActiveMission mission{};
    mission.opKind = 3;
    mission.gx = mission.gz = 550;
    mission.sectorKind = uint8_t(dynamic::SectorKind::Depot);
    BattleLayoutPreview preview{};
    assert(ComputeBattleLayout(g_parsed, assault, false, &mission, ".", preview));
    assert(preview.effectiveOpKind == 4 && preview.siteType == 7);
    mission.sectorKind = uint8_t(dynamic::SectorKind::Airfield);
    assault.opKind = 4;
    assault.needsLiveSite = true;
    assault.liveSiteType = 7;
    assert(ComputeBattleLayout(g_parsed, assault, false, &mission, ".", preview));
    assert(preview.effectiveOpKind == 3 && preview.siteType == 0);
    mission.opKind = 2;
    assert(ComputeBattleLayout(g_parsed, assault, false, &mission, ".", preview));
    assert(preview.effectiveOpKind == 6 && preview.defending);
    checkRepairStore();
    checkAirOperations();
    checkBattlefieldLayout();
    checkHeldAirfield(game);
    checkHoldSites(game);
    checkStrongpoints();
    checkFinalBattle();
    for (int i=0;i<3;++i) {
        CampaignDirectorSelectOffer(i);
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        auto text=ReadTextFile(g_cachedRedirect);
        assert(WriteTextFile("op"+std::to_string(i)+".txt",text));
        auto has=[&](const std::string& key){return text.find(key)!=std::string::npos;};
        auto grid=std::to_string(g_activeOp.objGridX)+" "+std::to_string(g_activeOp.objGridZ);
        assert(has("OBJECTIVE: BLUE OBJECTIVE_ONEKRADIUS "+grid));
        if (i!=2) {
            assert(has("MISSION_BLUE_DELIBERATE") && !has("OBJECTIVE: RED"));
        } else {
            assert(has("MISSION_BLUE_DEFEND_POS"));
            assert(has("MISSION_RED_BREAKTHRU") && has("OBJECTIVE: RED OBJECTIVE_ONEKRADIUS "+grid));
            assert(!has("LOGIC_MAIN_DEFENSE") && !has("ADDWAYPT: 550 550"));
            assert(has("LOGIC_MECH_ASSAULT") || has("LOGIC_TANK_ASSAULT"));
        }
    }
    // Exercise the actual SUPPORT writer with two stock flights. The briefing
    // must predict the one flight kept, replaced or removed on a Hard op.
    if (game.empty()) {
        const auto pos = source.find("START:");
        source.insert(pos, "SUPPORT: 61 580 580 180 0 560 560 3 0\r\nSUPPORT: 62 580 580 180 0 560 560 3 1\r\n");
        // Weather applies to stock NATO support as well as generated aircraft.
        auto weatherSource = source;
        weatherSource.insert(weatherSource.find("START:"),
            "SUPPORT: 89 550 550 0 0 560 560 2 2\r\nSUPPORT: 17 550 550 0 0 560 560 2 3\r\n"
            "SUPPORT: 64 580 580 180 0 560 560 3 0\r\nSUPPORT: 106 0 0 0 0 0 0 2 0\r\n");
        for (int wx : {1, 4, 11}) {
            auto input = weatherSource;
            input.replace(input.find("0 12 1 1"), 8, "0 12 " + std::to_string(wx) + " 1");
            assert(WriteTextFile("Game/battle.txt", input));
            assert(PrepareBoardLocked("Game/battle.txt", "."));
            CampaignDirectorSelectOffer(1);
            auto& raid = g_board.offers[1];
            assert(raid.difficulty == OP_DIFF_MEDIUM);
            for (int kind : {1, 2, 7}) {
                raid.opKind = kind;
                g_board.air.seed = 0;
                if (wx != 11) {
                    while (g_board.air.seed < 1000 && g_board.air.plan(raid.difficulty, kind).pid != 61)
                        ++g_board.air.seed;
                    assert(g_board.air.seed < 1000);
                }
                assert(GenerateEnhancedBattleLocked("Game/battle.txt", "."));
                auto battle = ReadTextFile(g_cachedRedirect);
                assert((battle.find("SUPPORT: 89 ") != std::string::npos) == (wx == 1));
                assert((battle.find("SUPPORT: 17 ") != std::string::npos) == (wx != 11));
                assert((battle.find("SUPPORT: 61 ") != std::string::npos) == (wx != 11));
                assert(battle.find("SUPPORT: 64 ") != std::string::npos);
                // A mortar section doesn't replace the howitzers or rockets of the raid.
                assert(battle.find("SUPPORT: 106 ") != std::string::npos);
                assert(battle.find(kind==1 ? "SUPPORT: 85 " : kind==2 ? "SUPPORT: 87 " : "SUPPORT: 86 ") != std::string::npos);
                auto orders = std::string(CampaignDirectorBuildOpsOrdersText(""));
                assert(orders.find(wx == 11 ? "Enemy air - none" : "Enemy air - A few Mi-24F") != std::string::npos);
            }
        }
        assert(WriteTextFile("Game/battle.txt", source));
        const auto airBefore = g_board.air;
        int pairs=0, scouts=0, longbows=0;
        for (unsigned seed=0; seed<1000; ++seed) {
            g_board.air.seed=seed;
            g_board.air.dark=false;
            const int pid=ServiceHeliPid(0,true);
            assert(pid==ServiceHeliPid(0,true) && ServiceHeliPid(0,false)!=18);
            pairs+=pid==17;
            scouts+=pid==21;
            longbows+=pid==18;
            g_board.air.dark=true;
            assert(ServiceHeliPid(0,true)!=21 && ServiceHeliPid(0,false)==17);
        }
        assert(pairs>500 && scouts>100 && longbows>100 && pairs+scouts+longbows==1000);
        g_board.air=airBefore;
        fixture.difficulty = 0; // a Hard campaign has Hard holds
        for (int status : {IADS_ACTIVE, IADS_DEGRADED, IADS_SUPPRESSED}) {
            auto& ts = g_theaterStore.SyncForCampaign(fixture);
            ts.iadsStatus = status;
            ts.iadsTurns = status == IADS_ACTIVE ? 0 : 1;
            assert(PrepareBoardLocked("Game/battle.txt", "."));
            CampaignDirectorSelectOffer(2);
            const auto& offer = g_board.offers[2];
            for (int expected : {0, 96, 61}) {
                g_board.air.seed = 0;
                while (g_board.air.seed < 1000 && g_board.air.plan(offer.difficulty, offer.opKind).pid != expected)
                    ++g_board.air.seed;
                assert(g_board.air.seed < 1000);
                assert(GenerateEnhancedBattleLocked("Game/battle.txt", "."));
                const auto battle = ReadTextFile(g_cachedRedirect);
                for (int pid : {61, 62, 96}) {
                    std::string tag = "SUPPORT: " + std::to_string(pid) + " ";
                    assert((battle.find(tag) != std::string::npos) == (expected == pid));
                    assert(battle.find(tag) == battle.rfind(tag));
                }
                assert((battle.find("SUPPORT: 89 ") != std::string::npos) == (status == IADS_SUPPRESSED));
                int flights=0;
                for (int pid : {17,18,21})
                    flights+=battle.find("SUPPORT: "+std::to_string(pid)+" ")!=std::string::npos;
                assert(flights == int(status != IADS_ACTIVE));
            }
        }
        fixture.difficulty = 1;
        checkMissionOffers();
        checkFuelShortage();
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
        // Random spends every point that any mix within the platoon limit can spend.
        const int mode=std::exchange(g_cfg.campaignMode,int(CAMPAIGN_DYNAMIC));
        std::set<std::vector<int>> mixes;
        for (int roll=0;roll<12;++roll) {
            ApplyRequisitionPresetLocked(3);
            assert(!g_board.useStockAllies && g_board.reqCount>=1 && g_board.reqCount<=g_board.reqMax);
            int spent=0,most=0;
            for (int i=0;i<g_board.reqCount;++i) spent+=RequisitionUnitCost(g_board.reqPids[i]);
            for (int a=0;a<n;++a) for (int b=a;b<n;++b) for (int c=b;c<n;++c) {
                const int sum=list[a].cost+(b>a && g_board.reqMax>1 ? list[b].cost : 0)+(c>b && b>a && g_board.reqMax>2 ? list[c].cost : 0);
                if (sum<=g_board.reqBudget) most=std::max(most,sum);
            }
            assert(spent==g_board.reqSpent && spent==most);
            mixes.emplace(g_board.reqPids,g_board.reqPids+g_board.reqCount);
        }
        assert(mixes.size()>1);
        g_cfg.campaignMode=mode;
    }
    std::printf("Campaign director checks passed including %d presets\n",tested);
    // A second stock write during distribution must not erase the Director plan.
    lan=true;
    g_cfg.campaignMode=CAMPAIGN_DYNAMIC;
    CampaignDirectorReset();
    assert(CampaignDirectorMaybeRedirectRead("Game/battle.txt",".").empty());
    for (int machine: {2,3,4}) {
        assert(PrepareBoardLocked("Game/battle.txt","."));
        assert(GenerateEnhancedBattleLocked("Game/battle.txt","."));
        coop::Mission m{};
        m.machine=machine;
        assert(coop::freeze(m));
        m.firstId=0x1000;
        assert(m.valid());
        m.firstId=-1;
        assert(!m.valid());
        m.firstId=0;
        CampaignDirectorOnBattleWrite();
        auto host=ReadTextFile(CampaignDirectorMaybeRedirectRead("Game/battle.txt","."));
        assert(host.find("RUNAI: RED")!=std::string::npos && host.find("PLATOON: 0 ")!=std::string::npos);
        assert(coop::accept(m));
        CampaignDirectorOnBattleWrite();
        auto wing=ReadTextFile(CampaignDirectorMaybeRedirectRead("Game/battle.txt","."));
        assert(wing==m.wingmanBattle() && !wing.empty());
        assert(host.find(wing.substr(0,wing.find('\r')))!=std::string::npos);
        assert(wing.find("MACHINE: "+std::to_string(machine))!=std::string::npos);
        assert(wing.find("PLATOON:")==std::string::npos && wing.find("RUNAI:")==std::string::npos);
        assert(g_lanOrders==m.orders && g_pendingSite.type==m.site);
        auto bad=m; bad.machine=1; assert(!coop::accept(bad));
        bad=m; std::strcpy(bad.world,"../poland"); assert(!coop::accept(bad));
        bad=m; bad.version++; assert(!coop::accept(bad));
        bad=m; bad.x=-1; assert(!coop::accept(bad));
        bad=m; std::memset(bad.orders,'X',sizeof bad.orders); assert(!coop::accept(bad));
        CampaignDirectorReset();
        assert(CampaignDirectorMaybeRedirectRead("Game/battle.txt",".").empty());
    }
    {   // The placed battlefield survives the trip, and a wingman sees each new hit once.
        auto reset=[] { fieldworks::active.clear(); fieldworks::fromMap=0; bunker::sites.clear(); objectives::planned={}; objectives::now={}; };
        reset();
        fieldworks::active={{fieldworks::Kind::Trench,500,600,1,0,40},{fieldworks::Kind::Net,1000,1100,0,1,12}};
        fieldworks::fromMap=1;
        bunker::Site s;
        s.id=0x01000040; s.base={1000,50,1100}; s.fx=0; s.fz=1; s.reinforced=true;
        bunker::sites.push_back(s);
        objectives::planned.count=2;
        objectives::planned.hold=true;
        objectives::now.garrison=4; objectives::now.hit=3;
        objectives::planned.goals[0]={objectives::Kind::Bunkers,10,11,0,false,"Bunkers"};
        objectives::planned.goals[1]={objectives::Kind::Main,30,31,objectives::Village,false,"Al Jahra"};
        auto field=coop::describe(7);
        assert(field.valid() && field.works==1 && field.bunkers==1 && field.goals==2 && field.ground==7);
        assert(field.hold==1 && field.garrison==4 && field.hit==3);
        reset();
        fieldworks::active={{fieldworks::Kind::Trench,500,600,1,0,40}};
        fieldworks::fromMap=1;
        std::vector<std::pair<uint32_t,bool>> seen;
        auto take=[&](unsigned now) { coop::apply(field,now,[&](uint32_t id,bool light) { seen.emplace_back(id,light); }); };
        take(1000);
        assert(fieldworks::active.size()==2 && bunker::find(s.id) && bunker::find(s.id)->reinforced && seen.empty());
        assert(fieldworks::reveal(1000,1100,1000) && !fieldworks::reveal(500,600,1000));
        field.fort[0].stunned=1; field.fort[0].hitAt=5; field.fort[0].firingAt=77;
        take(1010); take(1020);
        assert(seen.size()==1 && seen[0].second && fieldworks::active.size()==2 && fieldworks::active[1].fired);
        field.fort[0].breaches=2;
        take(1030); take(1040);
        assert(seen.size()==2 && !seen[1].second && bunker::sites[0].destroyed());
        auto wrong=field; wrong.works=65; assert(!wrong.valid());
        wrong=field; wrong.work[0].kind=3; assert(!wrong.valid());
        wrong=field; wrong.work[0].x=NAN; assert(!wrong.valid());
        wrong=field; wrong.fort[0].id=0; assert(!wrong.valid());
        wrong=field; wrong.goal[1].name[2]=1; assert(!wrong.valid());
        damage::Report r;
        assert(!r.valid());
        r.id=0x02000080; r.kind=1; r.zone=6; r.duration=700; r.spent[6][3]=4;
        assert(r.valid());
        auto bad=r; bad.kind=5; assert(!bad.valid());
        bad=r; bad.wear.heat[1]=4; assert(!bad.valid());
        bad=r; bad.spent[2][1]=5; assert(!bad.valid());
        bad=r; bad.unit=94; assert(!bad.valid());
        netproto::CampaignAdvert open{};
        for (auto& s : open.seats) s = {};
        open.seats[3].status=netproto::SEAT_OK;
        assert(!netproto::CanJoinBattle(open)); // in the lobby
        open.inBattle=1;
        assert(!netproto::CanJoinBattle(open));
        open.inBattle=2;
        assert(netproto::CanJoinBattle(open));
        open.seats[3].occupied=netproto::OCC_GUEST;
        open.seats[1].status=open.seats[2].status=netproto::SEAT_DOWN;
        assert(!netproto::CanJoinBattle(open)); // the host's own tank does not count
        coop::Near nearMiss{coop::Note::Near,0x02000001,0x01000002,150,1000,2000,0};
        assert(nearMiss.valid());
        nearMiss.delay=-1; assert(!nearMiss.valid()); nearMiss.delay=150;
        nearMiss.x=NAN; assert(!nearMiss.valid()); nearMiss.x=1000;
        nearMiss.shooter=nearMiss.victim; assert(!nearMiss.valid());
        range::Setup wide; // seven forces with routes do not fit one message
        wide.distance=50; wide.bearing=100; wide.enemy=4; wide.count=2; wide.move=range::Route;
        wide.ways={{-30,-20},{-15,-40},{-40,-15},{-15,-15}};
        for (int i=0;i<4;++i) wide.groups.push_back(static_cast<range::Group&>(wide));
        assert(wide.fits() && wide.valid());
        for (int i=0;i<2;++i) wide.groups.push_back({4,2,50,100,range::Attack});
        assert(!wide.fits() && !wide.valid());
        coop::Burst b;
        b.weapon=52; b.x=b.z=1000*256; b.y=60*256;
        assert(b.valid());
        auto off=b; off.x=192000*256; assert(!off.valid());
        off=b; off.weapon=69; assert(!off.valid());
        coop::Call call;
        assert(!call.valid());
        call.side=0x8000; call.phrase=46; call.args[1]=8;
        assert(call.valid());
        call.args[2]=0x400000; assert(!call.valid());
        resupply::Status truck;
        assert(truck.valid());
        truck.state=2; assert(!truck.valid()); // on its way, but which vehicle?
        truck.truck=0x01000090; truck.caller=2; truck.full[1][0]=12; assert(truck.valid());
        truck.full[1][5]=-2; assert(!truck.valid());
        coop::Platoon crews;
        assert(crews.valid());
        crews.crews=1; assert(!crews.valid()); // an empty roster is not a crew
        for (int t=0;t<4;++t) for (int j=0;j<4;++j) {
            auto& m=crews.roster[t][j];
            std::strcpy(m.name,"A. Crew"); m.post=uint8_t(crew::position(t,j)); m.rank=1; m.rating=20;
        }
        assert(crews.valid());
        crews.roster[3][3].rating=91; assert(!crews.valid());
        crew::Performance done{1,2,3,4,500};
        assert(done.valid() && done.plus(done).hits==4 && done.plus(done).distance==1000);
        done.distance=NAN; assert(!done.valid());
        done.distance=1; done.hits=-1; assert(!done.valid());
        reset();
    }
    lan=false;
    std::puts("LAN Director battle, per-tank files, retries and input validation OK");
    checkSettings(work);
    checkDeployment();
    checkDynamicCampaign(work);
    checkFormations();
    checkMissionRecovery();
    checkStrategicResolution();
    checkSectorsAiAndSimulator();
}
