#include "CvGameCoreDLLPCH.h"
#include "CvFieldArmy.h"
#include "CvGameCoreUtils.h"
#include "CvNationalMilitaryDispatcher.h"
#include "CvNotifications.h"
#include "CvTypes.h"
#include "CvUnitMovement.h"
#include "SPFieldDefense.h"
#include <map>
#include <set>

//	--------------------------------------------------------------------------------
/// The team of the owner's player, for every owner that does not name another one
TeamTypes CvArmyOwner::GetTeam() const
{
	return GET_PLAYER(GetPlayer()).getTeam();
}

//	--------------------------------------------------------------------------------
/// An owner who does not answer wants the city as soon as it can be had
ArmyStormAnswer CvArmyOwner::MayStorm(const CvFieldArmy&, const CvCity&, int)
{
	return ARMY_STORM;
}

namespace FieldArmy
{
// Nobody strikes a blow at a city that would leave less of him than this, in percent, unless the city falls
static const int MIN_HEALTH = 15;

// And the leader not even then if he would have less than this
static const int MIN_LEADER_HEALTH = 20;

// On the march nobody goes further ahead of the middle of the army than this, so that they arrive together. In a narrow pass they walk two
// by two, and then a quarter of their number is added. Siege weapons do not go ahead of the others
static const int MARCH_AHEAD = 4;
static const int MARCH_AHEAD_WEAPON = 2;

static const int COST_NOT_ASHORE = 500;				// a leader who comes over the sea does not wait in the water

// Enemies who are further away than this do not get to somebody in one turn
static const int MAX_DANGER_RANGE = 6;

// A siege weapon has enemies near if they are within this distance. Then somebody has to be with it, and it rather takes a longer way
static const int WEAPON_DANGER_RANGE = 4;

// The others do not storm a city if siege weapons get ready, or make it weak enough, within this number of turns
static const int MAX_WAIT_FOR_WEAPONS = 3;

// If siege weapons alone take too long, the others strike as soon as they reach this percentage of what they could do at best. Every turn that
// they wait longer, the city heals again what the weapons took from it
static const int ENOUGH_WITH_WEAPONS = 60;

// Those who are in front of a city go no longer way than this to a place beside it or to loot around it, in half moves
static const int MAX_COST_AROUND = 60;

//	--------------------------------------------------------------------------------
//	WHOSE ARMY
//	--------------------------------------------------------------------------------

// For whom this code works at the moment. The game core does one thing at a time, so one owner is enough
static CvArmyOwner* s_pOwner = NULL;
static PlayerTypes s_ePlayer = NO_PLAYER;
static TeamTypes s_eTeam = NO_TEAM;
static const CvArmyRules* s_pRules = NULL;
static CvArmyTurn* s_pTurn = NULL;

//	--------------------------------------------------------------------------------
Scope::Scope(CvArmyOwner& kOwner)
	: m_pBefore(s_pOwner)
	, m_eBeforePlayer(s_ePlayer)
	, m_eBeforeTeam(s_eTeam)
	, m_pBeforeRules(s_pRules)
	, m_pBeforeTurn(s_pTurn)
{
	s_pOwner = &kOwner;
	s_ePlayer = kOwner.GetPlayer();
	s_eTeam = kOwner.GetTeam();
	s_pRules = &kOwner.GetRules();
	s_pTurn = &kOwner.GetTurn();
}

//	--------------------------------------------------------------------------------
Scope::~Scope()
{
	s_pOwner = m_pBefore;
	s_ePlayer = m_eBeforePlayer;
	s_eTeam = m_eBeforeTeam;
	s_pRules = m_pBeforeRules;
	s_pTurn = m_pBeforeTurn;
}

//	--------------------------------------------------------------------------------
CvArmyOwner& Owner()
{
	CvAssertMsg(s_pOwner != NULL, "The army code was called without a FieldArmy::Scope");
	return *s_pOwner;
}

//	--------------------------------------------------------------------------------
PlayerTypes Player()
{
	CvAssertMsg(s_pOwner != NULL, "The army code was called without a FieldArmy::Scope");
	return s_ePlayer;
}

//	--------------------------------------------------------------------------------
TeamTypes Team()
{
	CvAssertMsg(s_pOwner != NULL, "The army code was called without a FieldArmy::Scope");
	return s_eTeam;
}

//	--------------------------------------------------------------------------------
const CvArmyRules& Rules()
{
	CvAssertMsg(s_pOwner != NULL, "The army code was called without a FieldArmy::Scope");
	return *s_pRules;
}

//	--------------------------------------------------------------------------------
CvArmyTurn& Turn()
{
	CvAssertMsg(s_pOwner != NULL, "The army code was called without a FieldArmy::Scope");
	return *s_pTurn;
}

//	--------------------------------------------------------------------------------
/// The unit that leads an army, or -1: not every army has a leader
static int LeaderOf(const CvFieldArmy& kArmy)
{
	return Owner().GetLeader(kArmy);
}

//	--------------------------------------------------------------------------------
/// May the army count this enemy unit? An owner who sees all of them is not asked
static bool Sees(const CvUnit& kUnit)
{
	return Rules().bSeesAll || Owner().SeesUnit(kUnit);
}

//	--------------------------------------------------------------------------------
/// Can the army see now what stands on this plot?
static bool SeesPlot(const CvPlot& kPlot)
{
	return Rules().bSeesAll || kPlot.isVisible(Team());
}

//	--------------------------------------------------------------------------------
/// Does an enemy stand here, as far as the army can see? The plot's own test only knows about stealth, not about the fog
static bool HasEnemyInSight(const CvPlot& kPlot)
{
	return SeesPlot(kPlot) && kPlot.isVisibleEnemyUnit(Player());
}

//	--------------------------------------------------------------------------------
/// Has the owner seen this plot? One who goes anywhere is not asked
static bool Knows(const CvPlot& kPlot)
{
	return Rules().bGoesAnywhere || Owner().KnowsPlot(kPlot);
}

//	--------------------------------------------------------------------------------
/// May a way of this unit lead over this plot, as far as the owner knows the plot and its borders? One who goes anywhere is not asked
static bool MayPass(const CvUnit& kUnit, const CvPlot& kPlot)
{
	return Rules().bGoesAnywhere || Owner().CanPass(kUnit, kPlot);
}

//	--------------------------------------------------------------------------------
//	WHAT THEY KNOW
//	An army may know what the game shows a human in the same place, and nothing else. Only an owner with bSeesAll knows the true map
//	--------------------------------------------------------------------------------

/// A number of turns at Standard speed, converted to the speed of this game
int ScaledTurns(int iTurns)
{
	return (iTurns * GC.getGame().getGameSpeedInfo().getConstructPercent() + 50) / 100;
}

//	--------------------------------------------------------------------------------
bool IsShip(const CvUnit& kUnit)
{
	return kUnit.getDomainType() == DOMAIN_SEA;
}

//	--------------------------------------------------------------------------------
/// Catapults, cannons and the like: they are made to shoot at cities, and cannot strike a blow. Archers and battering rams are none
bool IsSiegeWeapon(const CvUnit& kUnit)
{
	return kUnit.getUnitInfo().GetDefaultUnitAIType() == UNITAI_CITY_BOMBARD && !IsShip(kUnit) && kUnit.IsCanAttackRanged() && kUnit.GetRange() > 1 && !kUnit.IsCanAttackWithMove();
}

//	--------------------------------------------------------------------------------
int GetDistance(const CvPlot& kPlot, const CvPlot& kOther)
{
	return plotDistance(kPlot.getX(), kPlot.getY(), kOther.getX(), kOther.getY());
}

//	--------------------------------------------------------------------------------
int DistanceTo(const CvUnit& kUnit, const CvPlot& kPlot)
{
	return plotDistance(kUnit.getX(), kUnit.getY(), kPlot.getX(), kPlot.getY());
}

//	--------------------------------------------------------------------------------
/// A living unit of the army's player, or NULL
CvUnit* FindUnit(int iUnitID)
{
	CvUnit* pUnit = GET_PLAYER(Player()).getUnit(iUnitID);
	return (pUnit != NULL && !pUnit->isDelayedDeath() && pUnit->plot() != NULL) ? pUnit : NULL;
}

//	--------------------------------------------------------------------------------
CvCity* GetTarget(const CvFieldArmy& kArmy)
{
	return kArmy.IsActive() ? GET_PLAYER(kArmy.eEnemy).getCity(kArmy.iCityID) : NULL;
}

//	--------------------------------------------------------------------------------
/// In percent
int HealthOf(const CvUnit& kUnit)
{
	return kUnit.GetCurrHitPoints() * 100 / max(1, kUnit.GetMaxHitPoints());
}

//	--------------------------------------------------------------------------------
/// Strength of a unit in hundredths, less if it is wounded
int StrengthOf(const CvUnit& kUnit)
{
	// A visible enemy's nearby-strength bonus depends on what his team sees.
	const int iMelee = s_pRules != NULL && !Rules().bGoesAnywhere && kUnit.getOwner() != Player()
	    ? kUnit.GetOwnBaseCombatStrength() : kUnit.GetBaseCombatStrength(true);
	const int iBase = max(iMelee, kUnit.GetBaseRangedCombatStrength());
	return iBase * 100 * kUnit.GetCurrHitPoints() / max(1, kUnit.GetMaxHitPoints());
}

//	--------------------------------------------------------------------------------
/// All plots whose distance from a place is within these bounds
static void AddRing(const CvPlot& kPlace, int iMin, int iMax, std::vector<CvPlot*>& vpPlots)
{
	for(int iDX = -iMax; iDX <= iMax; iDX++)
	{
		for(int iDY = -iMax; iDY <= iMax; iDY++)
		{
			CvPlot* pPlot = plotXYWithRangeCheck(kPlace.getX(), kPlace.getY(), iDX, iDY, iMax);
			if(pPlot != NULL && GetDistance(kPlace, *pPlot) >= iMin)
				vpPlots.push_back(pPlot);
		}
	}
}

//	--------------------------------------------------------------------------------
/// Strength of all units of the army's player around a place, or of all their enemies there that the army may count, in hundredths
int SumStrength(const CvPlot& kPlace, int iMin, int iMax, bool bEnemies)
{
	std::vector<CvPlot*> vpPlots;
	AddRing(kPlace, iMin, iMax, vpPlots);
	int iStrength = 0;
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		if(!Rules().bGoesAnywhere && !SeesPlot(*vpPlots[i]))
			continue;
		for(int iUnit = 0; iUnit < vpPlots[i]->getNumUnits(); iUnit++)
		{
			const CvUnit* pUnit = vpPlots[i]->getUnitByIndex(iUnit);
			if(pUnit == NULL || (!Rules().bGoesAnywhere && !Sees(*pUnit)) || !pUnit->IsCombatUnit() || pUnit->isDelayedDeath())
				continue;
			if(bEnemies ? GET_TEAM(Team()).isAtWar(pUnit->getTeam()) && Sees(*pUnit) : pUnit->getOwner() == Player())
				iStrength += StrengthOf(*pUnit);
		}
	}
	return iStrength;
}

//	--------------------------------------------------------------------------------
/// A newly founded city in the fog need not have been revealed with the ground beneath it.
static bool KnownCity(const CvPlot& kPlot)
{
	if(Rules().bGoesAnywhere || SeesPlot(kPlot))
		return kPlot.isCity();
	const CvCity* pCity = Knows(kPlot) ? kPlot.getPlotCity() : NULL;
	return pCity != NULL && Owner().KnowsCity(*pCity);
}

//	--------------------------------------------------------------------------------
static bool ForeignCity(const CvPlot& kPlot)
{
	return KnownCity(kPlot) && (Rules().bGoesAnywhere ? kPlot.getOwner() : kPlot.getRevealedOwner(Team())) != Player();
}

//	--------------------------------------------------------------------------------
/// The tooltip shows pillage on remembered improvements and routes, even in the fog.
static int KnownLimit(const CvPlot& kPlot)
{
	if(Rules().bGoesAnywhere || SeesPlot(kPlot))
		return kPlot.getUnitLimit();
	if(KnownCity(kPlot))
		return GC.getCITY_UNIT_LIMIT();
	const ImprovementTypes eImprovement = kPlot.getRevealedImprovementType(Team());
	const CvImprovementEntry* pInfo = eImprovement != NO_IMPROVEMENT ? GC.getImprovementInfo(eImprovement) : NULL;
	return GC.getPLOT_UNIT_LIMIT() + (MOD_GLOBAL_STACKING_RULES && pInfo != NULL && !kPlot.IsImprovementPillaged() ? pInfo->GetAdditionalUnits() : 0);
}

//	--------------------------------------------------------------------------------
static bool KnownRoad(const CvPlot& kPlot)
{
	return (SeesPlot(kPlot) ? kPlot.isRoute() : kPlot.getRevealedRouteType(Team()) != NO_ROUTE) && !kPlot.IsRoutePillaged();
}

//	--------------------------------------------------------------------------------
/// An improvement of this player that those on land, or ships, can pillage, on a plot that the owner knows. In the fog it is what he saw there
/// last. Whether it is pillaged is no secret: the game shows it to everybody who has seen the plot
static bool IsLoot(const CvPlot& kPlot, PlayerTypes eOwner, bool bShip)
{
	if(!Knows(kPlot))
		return false;
	const bool bSees = SeesPlot(kPlot);
	const ImprovementTypes eImprovement = bSees ? kPlot.getImprovementType() : kPlot.getRevealedImprovementType(Team());
	const PlayerTypes eHere = bSees ? kPlot.getOwner() : kPlot.getRevealedOwner(Team());
	if(eHere != eOwner || eImprovement == NO_IMPROVEMENT || kPlot.IsImprovementPillaged() || kPlot.isWater() != bShip || KnownCity(kPlot))
		return false;
	const CvImprovementEntry* pkImprovement = GC.getImprovementInfo(eImprovement);
	return pkImprovement != NULL && !pkImprovement->IsPermanent() && !pkImprovement->IsGoody() && eImprovement != (ImprovementTypes)GC.getRUINS_IMPROVEMENT();
}

//	--------------------------------------------------------------------------------
/// Is a caravan or a cargo ship here?
static bool HasTrade(const CvPlot& kPlot, bool bShip)
{
	return SeesPlot(kPlot) && kPlot.isWater() == bShip && !kPlot.isCity() && GET_PLAYER(Player()).GetTrade()->ContainsEnemyTradeUnit(&kPlot);
}

//	--------------------------------------------------------------------------------
/// What raiders find around a city
static int CountLoot(const CvCity& kCity, bool bShip)
{
	std::vector<CvPlot*> vpPlots;
	AddRing(*kCity.plot(), 1, Rules().iDefenseRange, vpPlots);
	int iLoot = 0;
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		if(IsLoot(*vpPlots[i], kCity.getOwner(), bShip) || HasTrade(*vpPlots[i], bShip))
			iLoot++;
	}
	return iLoot;
}

//	--------------------------------------------------------------------------------
/// What these troops find around a city
int CountLootFor(const std::vector<int>& viUnits, const CvCity& kCity)
{
	bool abThere[2] = {false, false};	// somebody on land, at sea
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viUnits[i]);
		if(pUnit != NULL)
			abThere[IsShip(*pUnit) ? 1 : 0] = true;
	}
	return (abThere[0] ? CountLoot(kCity, false) : 0) + (abThere[1] ? CountLoot(kCity, true) : 0);
}

//	--------------------------------------------------------------------------------
/// Is a worker, a settler or another unit here that cannot fight? Only of interest where nobody defends it
static bool HasPrey(const CvPlot& kPlot)
{
	for(int i = 0; i < kPlot.getNumUnits(); i++)
	{
		const CvUnit* pUnit = kPlot.getUnitByIndex(i);
		if(pUnit != NULL && !pUnit->IsCombatUnit() && !pUnit->isTrade() && !pUnit->isDelayedDeath() && pUnit->getDomainType() != DOMAIN_AIR
		    && !pUnit->isInvisible(Team(), false) && GET_TEAM(Team()).isAtWar(pUnit->getTeam()) && Sees(*pUnit))
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// How many enemies as strong as this unit could attack it here in their next turn?
static int GetRisk(const CvUnit& kUnit, const CvPlot& kPlot)
{
	return GET_PLAYER(Player()).GetPlotDanger(*GC.getMap().plotByIndex(kPlot.GetPlotIndex())) / max(1, StrengthOf(kUnit));
}

//	--------------------------------------------------------------------------------
/// Is this an enemy who could attack somebody, as far as the army's team can see?
static bool IsDangerous(const CvUnit* pUnit)
{
	return pUnit != NULL && pUnit->IsCombatUnit() && !pUnit->isDelayedDeath() && !pUnit->isEmbarked() && pUnit->getDomainType() != DOMAIN_AIR
	    && !pUnit->isInvisible(Team(), false) && GET_TEAM(Team()).isAtWar(pUnit->getTeam()) && Sees(*pUnit);
}

//	--------------------------------------------------------------------------------
/// A civilization assumes the usual range, without inspecting the buildings in the city.
static int GetCityRange(const CvCity& kCity)
{
	return Rules().bGoesAnywhere && SeesPlot(*kCity.plot()) ? kCity.getBombardRange() : GC.getCITY_ATTACK_RANGE();
}

//	--------------------------------------------------------------------------------
/// Project a city attack from the unit's city modifier and the city banner.
static int CityAttackStrength(const CvUnit& kUnit, bool bShot)
{
	const int iBase = bShot ? kUnit.GetBaseRangedCombatStrength() : kUnit.GetOwnBaseCombatStrength();
	return max(1, iBase * (100 + kUnit.cityAttackModifier()));
}

//	--------------------------------------------------------------------------------
/// The public wound penalty to strength is separate from the damage roll.
static int UnitModifier(const CvUnit& kUnit)
{
	int iMod = kUnit.getExtraCombatPercent();
	if(kUnit.getDamage() > 0)
	{
		const int iWound = kUnit.getDamage() * GC.getWOUNDED_DAMAGE_MULTIPLIER() / max(1, kUnit.GetMaxHitPoints());
#if defined(MOD_ROG_CORE)
		if(kUnit.IsStrongerDamaged())
			return iMod + iWound;
		if(kUnit.IsFightWellDamaged())
			return iMod;
#endif
		iMod -= iWound;
	}
	return iMod;
}

//	--------------------------------------------------------------------------------
/// Only the two visible units' own modifiers. The full combat previews can consult
/// unseen aura sources, player policies, combat formulas and units in the fog.
static int MatchupModifier(const CvUnit& kUnit, const CvUnit& kOther, bool bAttacking, bool bRangedStrength)
{
	const UnitClassTypes eClass = kOther.getUnitClassType();
	const DomainTypes eDomain = kOther.getDomainType();
	int iMod = kUnit.getUnitClassModifier(eClass) + kUnit.domainModifier(eDomain);
	if(kOther.getUnitCombatType() != NO_UNITCOMBAT)
		iMod += kUnit.unitCombatModifier(kOther.getUnitCombatType());
	if(bAttacking)
	{
		iMod += kUnit.unitClassAttackModifier(eClass) + kUnit.domainAttack(eDomain);
		if(kOther.getDamage() > 0)
			iMod += kUnit.attackWoundedModifier();
	}
	else
		iMod += kUnit.unitClassDefenseModifier(eClass) + kUnit.domainDefense(eDomain);
	if(kOther.getDamage() > 0)
		iMod += kUnit.getExtraWoundedMod();
	if(bRangedStrength)
		iMod += kUnit.GetRangeSuppressModifier(&kOther);
#if defined(MOD_API_PROMOTION_TO_PROMOTION_MODIFIERS)
	if(MOD_API_PROMOTION_TO_PROMOTION_MODIFIERS)
	{
		iMod += kUnit.otherPromotionModifierByUnit(&kOther);
		iMod += bAttacking ? kUnit.otherPromotionAttackModifierByUnit(&kOther) : kUnit.otherPromotionDefenseModifierByUnit(&kOther);
	}
#endif
	return iMod;
}

//	--------------------------------------------------------------------------------
/// GetNumEnemyUnitsAdjacent counts even concealed units. Count just the ones
/// this army can see, excluding the unit whose flank bonus we are computing.
static int VisibleFlank(const CvUnit& kUnit, const CvUnit& kOther, const CvPlot& kCenter, bool bShot, const CvUnit* pFalling)
{
	const int iPerUnit = bShot ? GC.getBONUS_PER_ADJACENT_FRIEND_RANGED() + kUnit.GetRangedFlankAttackModifier()
	    : GC.getBONUS_PER_ADJACENT_FRIEND();
	if(!iPerUnit)
		return 0;
	int iCount = 0;
	for(int i = 0; i < NUM_DIRECTION_TYPES; ++i)
	{
		const CvPlot* pPlot = plotDirection(kCenter.getX(), kCenter.getY(), (DirectionTypes)i);
		if(!pPlot || !SeesPlot(*pPlot))
			continue;
		for(int j = 0; j < pPlot->getNumUnits(); ++j)
		{
			const CvUnit* pFriend = pPlot->getUnitByIndex(j);
			if(pFriend && pFriend != &kUnit && pFriend != pFalling && Sees(*pFriend) && !pFriend->isDelayedDeath() && !pFriend->isEmbarked()
			    && pFriend->IsCombatUnit() && pFriend->getDomainType() == kOther.getDomainType()
			    && GET_TEAM(pFriend->getTeam()).isAtWar(kOther.getTeam()))
				++iCount;
		}
	}
	const int iPercent = bShot ? kUnit.GetRangedFlankAttackModifierPercent() : kUnit.GetFlankAttackModifier();
	return iCount * iPerUnit * (100 + max(0, iPercent)) / 100;
}

//	--------------------------------------------------------------------------------
static int ProjectedAttack(const CvUnit& kUnit, const CvUnit& kDefender, const CvPlot& kTarget, bool bShot, const CvUnit* pFalling = NULL)
{
	int iMod = UnitModifier(kUnit) + kUnit.getAttackModifier() + MatchupModifier(kUnit, kDefender, true, bShot);
	if(bShot)
		iMod += kUnit.GetRangedAttackModifier();
#if defined(MOD_PROMOTION_NEW_EFFECT_FOR_SP)
	else
		iMod += kUnit.GetMeleeAttackModifier();
#endif
	if(SeesPlot(kTarget))
	{
		if(kDefender.atPlot(kTarget) && kDefender.getFortifyTurns() > 0)
			iMod += kUnit.attackFortifiedModifier();
		if(kTarget.isOpenGround())
			iMod += kUnit.openAttackModifier() + (bShot ? kUnit.openRangedAttackModifier() : 0);
		if(kTarget.isRoughGround())
			iMod += kUnit.roughAttackModifier() + (bShot ? kUnit.roughRangedAttackModifier() : 0);
		if(kTarget.isHills())
			iMod += kUnit.hillsAttackModifier();
		iMod += VisibleFlank(kUnit, kDefender, kTarget, bShot, pFalling);
		// A unit that has to move first has no known crossing yet.
		if(!bShot && DistanceTo(kUnit, kTarget) == 1)
		{
			if(!kUnit.isRiverCrossingNoPenalty() && kUnit.plot()->isRiverCrossing(directionXY(kUnit.plot(), &kTarget)))
				iMod += GC.getRIVER_ATTACK_MODIFIER();
			if(!kUnit.isAmphib() && kUnit.getDomainType() == DOMAIN_LAND && kUnit.plot()->isWater() && !kTarget.isWater())
				iMod += GC.getAMPHIB_ATTACK_MODIFIER();
		}
	}
	return SPFieldDefense::Strength(bShot ? kUnit.GetBaseRangedCombatStrength() : kUnit.GetOwnBaseCombatStrength(), iMod);
}

//	--------------------------------------------------------------------------------
/// The defender might be considering a move to kPlot. No fortification follows it there.
static int ProjectedDefense(const CvUnit& kUnit, const CvPlot& kPlot, const CvUnit* pAttacker, bool bShot, const CvUnit* pFalling = NULL)
{
	if(kPlot.isWater() && !IsShip(kUnit) && (kUnit.isEmbarked() || !kUnit.atPlot(kPlot)))
		return max(1, kUnit.GetEmbarkedUnitDefense());
	const int iRanged = bShot ? kUnit.GetBaseRangedCombatStrength() : 0;
	const bool bRanged = SPFieldDefense::UseRanged(bShot, IsShip(kUnit), kUnit.isRangedSupportFire(), iRanged);
	int iMod = UnitModifier(kUnit) + kUnit.GetOwnDefenseModifier();
	if(pAttacker)
	{
		iMod += MatchupModifier(kUnit, *pAttacker, false, bRanged);
		if(!bShot && DistanceTo(*pAttacker, kPlot) == 1)
			iMod += VisibleFlank(kUnit, *pAttacker, *pAttacker->plot(), false, pFalling);
	}
	// A city shot has no attacking unit for ranged-vs-ranged modifiers.
	if(bShot && (!bRanged || pAttacker))
		iMod += kUnit.rangedDefenseModifier();
#if defined(MOD_ROG_CORE)
	if(!bShot)
		iMod += kUnit.getMeleeDefenseModifier();
#endif
	if(SeesPlot(kPlot))
	{
		const int iTerrain = kPlot.defenseModifier(kUnit.getTeam(), false);
		if(!kUnit.noDefensiveBonus() || iTerrain < 0)
			iMod += iTerrain;
		if(kPlot.isOpenGround())
			iMod += kUnit.openDefenseModifier();
		if(kPlot.isRoughGround())
			iMod += kUnit.roughDefenseModifier();
		if(kPlot.isHills())
			iMod += kUnit.hillsDefenseModifier();
		if(kUnit.atPlot(kPlot) && !kUnit.isRangedSupportFire())
			iMod += kUnit.getFortifyTurns() * GC.getFORTIFY_MODIFIER_PER_TURN();
	}
	const int iPercent = bRanged ? GC.getRANGE_ATTACK_RANGED_DEFENDER_MOD()
	    : (pAttacker && IsShip(*pAttacker) && IsShip(kUnit) ? GC.getNAVAL_COMBAT_DEFENDER_STRENGTH_MULTIPLIER() : 100);
	return SPFieldDefense::Strength(bRanged ? iRanged : kUnit.GetOwnBaseCombatStrength(), iMod, iPercent);
}

//	--------------------------------------------------------------------------------
/// Both types of attack use the same strength curve. Scale its deterministic result by the usual
/// damage of a shot. Use our own unit for the calculation, never an enemy player's policy modifiers.
static int ExpectedShot(const CvUnit& kOurs, int iAttack, int iDefense, int iDamage)
{
	const int iBlow = 2 * GC.getATTACK_SAME_STRENGTH_MIN_DAMAGE() + GC.getATTACK_SAME_STRENGTH_POSSIBLE_EXTRA_DAMAGE() - 1;
	const int iShot = 2 * GC.getRANGE_ATTACK_SAME_STRENGTH_MIN_DAMAGE() + GC.getRANGE_ATTACK_SAME_STRENGTH_POSSIBLE_EXTRA_DAMAGE() - 1;
	return max(1, (int)((__int64)kOurs.getCombatDamage(iAttack, iDefense, iDamage, false, false, false) * iShot / max(1, iBlow)));
}

//	--------------------------------------------------------------------------------
/// Could all enemies who are in sight and close enough take these hit points from a unit in their next turn if it stood here? Only so many
/// of them find a place to strike a blow from. Nobody can attack those in a city. Optionally somebody who is about to fall does not count
static bool IsDeadly(const CvUnit& kUnit, const CvPlot& kPlot, int iHitPoints, const CvUnit* pFalling = NULL)
{
	if(KnownCity(kPlot))
		return false;
	const bool bEstimate = !Rules().bGoesAnywhere;
	int iDamage = 0;
	int iPlaces = 0;
	std::vector<int> viBlows;
	std::vector<CvPlot*> vpPlots;
	AddRing(kPlot, 1, MAX_DANGER_RANGE, vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		const CvPlot& kFrom = *vpPlots[i];
		if(!Knows(kFrom))
			continue;
		const int iDistance = GetDistance(kPlot, kFrom);
		const CvCity* pCity = kFrom.getPlotCity();
		if(pCity != NULL && Owner().KnowsCity(*pCity) && GET_TEAM(Team()).isAtWar(pCity->getTeam()) && iDistance <= GetCityRange(*pCity))
			iDamage += bEstimate ? ExpectedShot(kUnit, max(1, pCity->getStrengthValue() * GC.getCITY_RANGED_ATTACK_STRENGTH_MULTIPLIER() / 100),
			    ProjectedDefense(kUnit, kPlot, NULL, true), 0)
			    : pCity->rangeCombatDamage(&kUnit, NULL, false);
		if(iDistance == 1 && kFrom.isWater() == kPlot.isWater() && !kFrom.isImpassable() && !kFrom.isMountain() && ((bEstimate && !SeesPlot(kFrom)) || kFrom.getNumDefenders(Player()) == 0))
			iPlaces += KnownLimit(kFrom);
		for(int iUnit = 0; kFrom.isVisible(Team()) && iUnit < kFrom.getNumUnits(); iUnit++)
		{
			const CvUnit* pEnemy = kFrom.getUnitByIndex(iUnit);
			if(pEnemy == pFalling || !IsDangerous(pEnemy) || (bEstimate && (pEnemy->IsCityAttackOnly() || pEnemy->isCargo())))
				continue;
			const int iMoves = (pEnemy->maxMoves() + GC.getMOVE_DENOMINATOR() - 1) / GC.getMOVE_DENOMINATOR();
			if(pEnemy->IsCanAttackRanged())
			{
				const int iSteps = max(0, iMoves - (pEnemy->isMustSetUpToRangedAttack() ? 2 : 1));
				if(iDistance <= pEnemy->GetRange() + iSteps)
					iDamage += bEstimate ? ExpectedShot(kUnit, ProjectedAttack(*pEnemy, kUnit, kPlot, true, pFalling),
					    ProjectedDefense(kUnit, kPlot, pEnemy, true, pFalling), pEnemy->getDamage()) : pEnemy->GetRangeCombatDamage(&kUnit, NULL, false);
			}
			else if(IsShip(*pEnemy) == kPlot.isWater() && iDistance <= iMoves)
			{
				if(bEstimate)
				{
					if(pEnemy->IsCanAttackWithMove())
						viBlows.push_back(kUnit.getCombatDamage(ProjectedAttack(*pEnemy, kUnit, kPlot, false, pFalling),
						    ProjectedDefense(kUnit, kPlot, pEnemy, false, pFalling), pEnemy->getDamage(), false, false, false));
					continue;
				}
				const bool bEmbarked = kPlot.isWater() && !IsShip(kUnit);
				const int iAttack = max(1, pEnemy->GetMaxAttackStrength(NULL, &kPlot, &kUnit));
				const int iDefense = max(1, bEmbarked ? kUnit.GetEmbarkedUnitDefense() : kUnit.GetMaxDefenseStrength(&kPlot, pEnemy));
				viBlows.push_back(pEnemy->getCombatDamage(iAttack, iDefense, pEnemy->getDamage(), false, false, false));
			}
		}
	}
	std::sort(viBlows.begin(), viBlows.end());
	for(; !viBlows.empty() && iPlaces > 0; iPlaces--)
	{
		iDamage += viBlows.back();
		viBlows.pop_back();
	}
	return iDamage >= iHitPoints;
}

//	--------------------------------------------------------------------------------
/// Is an enemy in sight who could come here soon?
static bool HasEnemiesNear(const CvPlot& kPlot)
{
	std::vector<CvPlot*> vpPlots;
	AddRing(kPlot, 0, WEAPON_DANGER_RANGE, vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		for(int iUnit = 0; vpPlots[i]->isVisible(Team()) && iUnit < vpPlots[i]->getNumUnits(); iUnit++)
		{
			if(IsDangerous(vpPlots[i]->getUnitByIndex(iUnit)))
				return true;
		}
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Can this unit protect a siege weapon of its army?
static bool IsProtector(const CvUnit& kUnit, const CvUnit& kWeapon)
{
	return Owner().IsComrade(kUnit, kWeapon) && !kUnit.isDelayedDeath() && !kUnit.isEmbarked() && !IsShip(kUnit)
	    && kUnit.IsCanAttackWithMove() && HealthOf(kUnit) >= Rules().iRetreatPercent;
}

//	--------------------------------------------------------------------------------
/// Somebody on this plot who protects a siege weapon there: enemies have to beat him first
static const CvUnit* FindProtector(const CvUnit& kWeapon, const CvPlot& kPlot, const CvUnit* pExcept = NULL)
{
	for(int i = 0; i < kPlot.getNumUnits(); i++)
	{
		const CvUnit* pUnit = kPlot.getUnitByIndex(i);
		if(pUnit != NULL && pUnit != pExcept && (Rules().bGoesAnywhere || pUnit->getOwner() == Player()) && IsProtector(*pUnit, kWeapon))
			return pUnit;
	}
	return NULL;
}

//	--------------------------------------------------------------------------------
/// Is somebody on this plot or beside it who protects a siege weapon there?
static bool HasProtection(const CvUnit& kWeapon, const CvPlot& kPlot, const CvUnit* pExcept = NULL)
{
	std::vector<CvPlot*> vpPlots;
	AddRing(kPlot, 0, 1, vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		if(FindProtector(kWeapon, *vpPlots[i], pExcept) != NULL)
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// What it costs a siege weapon to stand here: it does not stay alone with enemies near, and two of them leave no room for anybody else
int GetProtectionCost(const CvUnit& kWeapon, const CvPlot& kPlot)
{
	if(KnownCity(kPlot) || FindProtector(kWeapon, kPlot) != NULL)
		return 0;
	int iCost = 1;
	for(int i = 0; i < kPlot.getNumUnits(); i++)
	{
		const CvUnit* pUnit = kPlot.getUnitByIndex(i);
		if(pUnit != NULL && pUnit->GetID() != kWeapon.GetID() && pUnit->getOwner() == Player() && IsSiegeWeapon(*pUnit))
			iCost++;
	}
	if(HasProtection(kWeapon, kPlot))
		return iCost;
	return iCost + (HasEnemiesNear(kPlot) ? COST_ALONE : 4);		// somebody may come whom nobody has seen yet
}

//	--------------------------------------------------------------------------------
/// Could a unit fall here in the next turn of its enemies? A healthy siege weapon beside a protector takes that risk, otherwise a few enemies
/// in a city could keep all of them away. Once it is hurt it is only safe with a protector on its plot who is safe himself
bool IsInDanger(const CvUnit& kUnit, const CvPlot& kPlot)
{
	if(IsSiegeWeapon(kUnit) && HealthOf(kUnit) >= Rules().iReturnPercent && HasProtection(kUnit, kPlot))
		return false;
	const CvUnit* pProtector = IsSiegeWeapon(kUnit) ? FindProtector(kUnit, kPlot) : NULL;
	const CvUnit& kDefender = (pProtector != NULL) ? *pProtector : kUnit;
	return IsDeadly(kDefender, kPlot, kDefender.GetCurrHitPoints());
}

//	--------------------------------------------------------------------------------
//	THIS TURN
//	--------------------------------------------------------------------------------

/// Only the owner's marked invasions use the landing rules, including after the first troops get ashore
static bool IsLanding(const CvFieldArmy& kArmy)
{
	return Rules().bNavalInvasion && kArmy.iCommitUntil == CvFieldArmy::LANDING;
}

//	--------------------------------------------------------------------------------
/// Is a place on another landmass, and can this unit get there over the sea? Troops do not embark for anything else
bool MustCross(const CvUnit& kUnit, const CvPlot& kGoal)
{
	return !IsShip(kUnit) && !kGoal.isWater() && kUnit.plot()->getArea() != kGoal.getArea() && kUnit.CanEverEmbark();
}

//	--------------------------------------------------------------------------------
/// From one place on land to another nobody embarks
int GetRouteFlags(const CvUnit& kUnit, const CvPlot& kGoal)
{
	return (IsShip(kUnit) || kUnit.plot()->isWater() || kGoal.isWater()) ? 0 : CvUnit::MOVEFLAG_NO_WATER_ON_PATH;
}

static bool IsOnWay(const CvUnit& kUnit, const CvPlot& kPlot, bool bCross);

//	--------------------------------------------------------------------------------
/// The engine charges zones of control and consults actual borders even out of sight. A civilization
/// projects only visible steps. After the first step the next search starts with the actual moves left.
static int ProjectedCost(const CvUnit& kUnit, const CvPlot& kFrom, const CvPlot& kTo)
{
	const int iMove = max(1, GC.getMOVE_DENOMINATOR());
	if(!IsShip(kUnit) && KnownRoad(kFrom) && KnownRoad(kTo))
		return max(1, iMove / 2);
	return kTo.isRoughGround() && !kUnit.ignoreTerrainCost() ? 2 * iMove : iMove;
}

//	--------------------------------------------------------------------------------
Reach::Reach(const CvUnit& kUnit, bool bCross)
{
	CvMap& kMap = GC.getMap();
	const CvPlot& kHere = *kUnit.plot();
	const bool bAshore = !IsShip(kUnit) && !kHere.isWater() && !bCross;
	m_viMoves.assign(kMap.numPlots(), -1);
	if(!Rules().bGoesAnywhere)
		m_viFirst.assign(kMap.numPlots(), -1);
	m_vbStay.assign(kMap.numPlots(), false);
	m_viMoves[kHere.GetPlotIndex()] = kUnit.movesLeft();

	std::vector<bool> vbClosed(kMap.numPlots(), false);
	std::vector<int> viOpen(1, kHere.GetPlotIndex());
	for(size_t i = 0; i < viOpen.size(); i++)
	{
		const CvPlot* pPlot = kMap.plotByIndex(viOpen[i]);
		const int iMoves = m_viMoves[viOpen[i]];
		for(int iDirection = 0; iMoves > 0 && iDirection < NUM_DIRECTION_TYPES; iDirection++)
		{
			const CvPlot* pNext = plotDirection(pPlot->getX(), pPlot->getY(), (DirectionTypes)iDirection);
			if(pNext == NULL || vbClosed[pNext->GetPlotIndex()])
				continue;
			int& iNextMoves = m_viMoves[pNext->GetPlotIndex()];
			if(!Rules().bGoesAnywhere)
			{
				if(iNextMoves < 0 && (!SeesPlot(*pNext) || !IsOnWay(kUnit, *pNext, bCross) || ForeignCity(*pNext)
				    || HasEnemyInSight(*pNext) || !HasRoom(*pNext, kUnit) || pNext->isMountain()))
				{
					vbClosed[pNext->GetPlotIndex()] = true;
					continue;
				}
				const int iLeft = max(0, iMoves - ProjectedCost(kUnit, *pPlot, *pNext));
				if(iLeft > iNextMoves)
				{
					iNextMoves = iLeft;
					m_viFirst[pNext->GetPlotIndex()] = i == 0 ? pNext->GetPlotIndex() : m_viFirst[viOpen[i]];
					viOpen.push_back(pNext->GetPlotIndex());
				}
				continue;
			}
			const bool bWrongGround = !pNext->isCity() && (pNext->isWater() ? bAshore : IsShip(kUnit));
			if(iNextMoves < 0 && (bWrongGround || !kUnit.canMoveInto(*pNext, CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE)))
			{
				vbClosed[pNext->GetPlotIndex()] = true;
				continue;
			}
			const DomainTypes eDomain = (pNext->isWater() || kUnit.isEmbarked()) ? DOMAIN_SEA : kUnit.getDomainType();
			const int iLeft = max(0, iMoves - CvUnitMovement::MovementCost(&kUnit, pPlot, pNext, kUnit.baseMoves(eDomain), kUnit.maxMoves(), iMoves));
			if(iLeft > iNextMoves)
			{
				iNextMoves = iLeft;
				viOpen.push_back(pNext->GetPlotIndex());
			}
		}
	}

	for(size_t i = 0; i < viOpen.size(); i++)
	{
		const CvPlot& kPlot = *kMap.plotByIndex(viOpen[i]);
		if(m_vbStay[viOpen[i]] || (Rules().bGoesAnywhere && i > 0 && (kPlot.isMountain() || !kUnit.canMoveInto(kPlot, CvUnit::MOVEFLAG_DESTINATION | CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE))))
			continue;
		m_vbStay[viOpen[i]] = true;
		m_viPlots.push_back(viOpen[i]);
	}
}

//	--------------------------------------------------------------------------------
/// Where does the unit get beside this plot with moves left, so that it can attack it? Bit by direction. With bIfRoom also where somebody
/// would have to make room for it
int Reach::GetPlacesBeside(const CvPlot& kPlot, bool bIfRoom) const
{
	int iPlaces = 0;
	for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
	{
		const CvPlot* pPlot = plotDirection(kPlot.getX(), kPlot.getY(), (DirectionTypes)iDirection);
		if(pPlot != NULL && HasMovesLeft(*pPlot) && (m_vbStay[pPlot->GetPlotIndex()] || (bIfRoom && !pPlot->isCity() && !pPlot->isMountain())))
			iPlaces |= 1 << iDirection;
	}
	return iPlaces;
}

//	--------------------------------------------------------------------------------
/// For an attack, first approach the best reachable neighbour. Never use a pathfinder's choice of route
/// to decide which side to approach from.
const CvPlot* Reach::FirstStep(const CvPlot& kGoal) const
{
	if(m_viFirst.empty())
		return &kGoal;
	int iStep = m_viFirst[kGoal.GetPlotIndex()];
	if(iStep < 0 && (HasEnemyInSight(kGoal) || ForeignCity(kGoal)))
	{
		int iMost = 0;
		for(int iDir = 0; iDir < NUM_DIRECTION_TYPES; iDir++)
		{
			const CvPlot* pNext = plotDirection(kGoal.getX(), kGoal.getY(), (DirectionTypes)iDir);
			if(pNext != NULL && m_viMoves[pNext->GetPlotIndex()] > iMost)
			{
				iMost = m_viMoves[pNext->GetPlotIndex()];
				iStep = m_viFirst[pNext->GetPlotIndex()];
				if(iStep < 0)
					return &kGoal;	// already beside it
			}
		}
	}
	return GC.getMap().plotByIndex(iStep);
}

//	--------------------------------------------------------------------------------
/// A healthy combat ship in the detachment, even after spending its moves on guard duty
static bool CanEscort(const CvUnit& kShip)
{
	return IsShip(kShip) && kShip.IsCombatUnit() && kShip.IsCanAttack() && !kShip.IsImmobile() && !kShip.isCargo() && !kShip.hasCargo()
	    && kShip.getArmyID() == FFreeList::INVALID_INDEX && kShip.GetProvinceTask() == PROVINCE_TASK_NONE && kShip.GetProvinceLevy() < 0
	    && kShip.plot()->isShallowWater() && HealthOf(kShip) >= Rules().iRetreatPercent;
}

//	--------------------------------------------------------------------------------
/// A ship has to be in this army now. An order, battle or script may have taken it away
static bool HasEscort(const CvFieldArmy& kArmy, const CvPlot& kPlot, const CvUnit* pExcept = NULL)
{
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pShip = FindUnit(kArmy.viUnits[i]);
		if(pShip != NULL && pShip != pExcept && CanEscort(*pShip) && DistanceTo(*pShip, kPlot) <= 1 && Owner().FindArmyOf(*pShip) == &kArmy)
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Will the move leave a soldier afloat without cover? This applies to the escort's moves too
static bool KeepsCover(const CvFieldArmy& kArmy, const CvUnit& kUnit, const CvPlot& kGoal)
{
	if(!IsShip(kUnit))
	{
		if(kGoal.isWater())
			return HasEscort(kArmy, kGoal);
		// Judge the actual shore, which need not be the planned meeting. Cover has to last
		// until disembarkation, even if the path check took away the last ship.
		return !kUnit.isEmbarked() || (SeesPlot(kGoal) && HasEscort(kArmy, *kUnit.plot())
		    && !IsDeadly(kUnit, kGoal, kUnit.GetCurrHitPoints()));
	}
	if(!CanEscort(kUnit))
		return false;
	bool bNeeded = false;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pTroop = FindUnit(kArmy.viUnits[i]);
		if(pTroop != NULL && pTroop->isEmbarked() && DistanceTo(*pTroop, *kUnit.plot()) <= 1
		    && !HasEscort(kArmy, *pTroop->plot(), &kUnit))
		{
			if(DistanceTo(*pTroop, kGoal) > 1)
				return false;
			bNeeded = true;
		}
	}
	return !bNeeded || !IsDeadly(kUnit, kGoal, kUnit.GetCurrHitPoints());
}

//	--------------------------------------------------------------------------------
/// An event can release a soldier, assign another command or dispatch a province task.
static bool StillOurs(const CvFieldArmy& kArmy, const CvUnit& kUnit)
{
	return kArmy.HasUnit(kUnit.GetID()) && Owner().FindArmyOf(kUnit) == &kArmy && !GET_PLAYER(Player()).isHuman()
	    && kUnit.getArmyID() == FFreeList::INVALID_INDEX && kUnit.GetProvinceTask() == PROVINCE_TASK_NONE && kUnit.GetProvinceLevy() < 0
	    && !kUnit.isCargo() && !kUnit.hasCargo();
}

//	--------------------------------------------------------------------------------
/// A support shot can leave the original attack in the queue even when the attacker is not yet in combat.
static bool ReadyForOrder(const CvFieldArmy& kArmy, const CvUnit& kUnit)
{
	const CvCity* pCity = GetTarget(kArmy);
	return pCity != NULL && GET_TEAM(Team()).isAtWar(pCity->getTeam()) && StillOurs(kArmy, kUnit)
	    && !kUnit.IsImmobile() && !kUnit.TurnProcessed() && kUnit.canMove() && !kUnit.isInCombat() && !kUnit.IsBusy() && kUnit.GetLengthMissionQueue() == 0;
}

//	--------------------------------------------------------------------------------
/// Keep only ids and a map plot across an event. A failed attempt ends this soldier's orders for the turn.
/// Returning true also stops callers from trying another choice with a possibly invalid pointer.
struct FieldOrder
{
	int iArmy;
	int iUnit;
	const CvPlot* pFrom;

	explicit FieldOrder(const CvUnit& kUnit)
	    : iArmy(Turn().iArmy < Turn().viArmies.size() ? Turn().viArmies[Turn().iArmy] : -1)
	    , iUnit(kUnit.GetID()), pFrom(kUnit.plot()) {}

	CvUnit* Actor() const
	{
		CvUnit* pUnit = FindUnit(iUnit);
		const CvFieldArmy* pArmy = iArmy < 0 ? NULL : Owner().FindArmy(iArmy, false);
		return pUnit != NULL && pArmy != NULL && pUnit->plot() == pFrom && ReadyForOrder(*pArmy, *pUnit) ? pUnit : NULL;
	}

	bool Stop() const
	{
		Turn().sStopped.insert(iUnit);
		return true;
	}
};

//	--------------------------------------------------------------------------------
/// A civilization orders a visible neighbour and rejects any preflight detour. The engine
/// still checks movement, combat and stacking at mission start.
static bool OrderStep(CvUnit* pUnit, const CvPlot& kGoal)
{
	const FieldOrder kOrder(*pUnit);
	if(kOrder.Actor() == NULL || !SeesPlot(kGoal))
		return kOrder.Stop();
	const CvPlot* pStep = DistanceTo(*pUnit, kGoal) == 1 ? &kGoal : Reach(*pUnit).FirstStep(kGoal);
	if(pStep == NULL || !SeesPlot(*pStep) || DistanceTo(*pUnit, *pStep) != 1 || !MayPass(*pUnit, *pStep))
		return kOrder.Stop();
	const bool bAttack = HasEnemyInSight(*pStep) || ForeignCity(*pStep);
	const int iFlags = GetRouteFlags(*pUnit, *pStep);
	const int iCheck = CvUnit::MOVEFLAG_DESTINATION | CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE | (bAttack ? CvUnit::MOVEFLAG_ATTACK : 0);
	if(!pUnit->canMoveInto(*pStep, iCheck))
		return kOrder.Stop();
	pUnit = kOrder.Actor();
	int iTurns = 0;
	if(pUnit == NULL || !pUnit->GeneratePath(pStep, iFlags, false, &iTurns) || iTurns != 1)
		return kOrder.Stop();
	pUnit = kOrder.Actor();
	if(pUnit == NULL || !SeesPlot(*pStep) || !MayPass(*pUnit, *pStep) || bAttack != (HasEnemyInSight(*pStep) || ForeignCity(*pStep)) || !HasRoom(*pStep, *pUnit))
		return kOrder.Stop();
	const CvPathNodeArray& kPath = pUnit->GetPathNodeArray();
	if(kPath.size() != 2 || kPath[0].m_iX != pStep->getX() || kPath[0].m_iY != pStep->getY()
	    || kPath[1].m_iX != pUnit->getX() || kPath[1].m_iY != pUnit->getY())
		return kOrder.Stop();
	const CvFieldArmy& kArmy = *Owner().FindArmyOf(*pUnit);
	const bool bMarch = IsLanding(kArmy) && kArmy.ePhase == CvFieldArmy::PHASE_MARCH;
	if(!IsOnWay(*pUnit, *pStep, bMarch) || (bMarch && (bAttack || !KeepsCover(kArmy, *pUnit, *pStep))))
		return kOrder.Stop();
	if(ForeignCity(*pStep) && (GetTarget(kArmy) != pStep->getPlotCity() || Turn().iStormAnswer != ARMY_STORM))
		return kOrder.Stop();
	pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pStep->getX(), pStep->getY(), iFlags);
	return true;
}

//	--------------------------------------------------------------------------------
/// A civilization commits to a single attempt. A king may try another way. The unit may be dead afterwards.
bool GoTo(CvUnit* pUnit, const CvPlot& kGoal)
{
	if(!Rules().bGoesAnywhere)
		return OrderStep(pUnit, kGoal);
	int iTurns = 0;
	const int iFlags = GetRouteFlags(*pUnit, kGoal);
	if(!pUnit->GeneratePath(&kGoal, iFlags, false, &iTurns) || iTurns > 1)
		return false;
	pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), kGoal.getX(), kGoal.getY(), iFlags);
	return true;
}

//	--------------------------------------------------------------------------------
//	WAYS
//	They lead through enemies, because the troops attack whoever is in their way, but not through foreign cities
//	--------------------------------------------------------------------------------

/// Is this plot within range of an enemy city that the owner knows?
static bool IsUnderFire(const CvPlot& kPlot)
{
	std::vector<bool>& vbUnderFire = Turn().vbUnderFire;
	if(vbUnderFire.empty())
	{
		vbUnderFire.assign(GC.getMap().numPlots(), false);
		// A civilization can also come under fire from a known king's city.
		const int iPlayers = Rules().bGoesAnywhere ? MAX_CIV_PLAYERS : MAX_PLAYERS;
		for(int iPlayerLoop = 0; iPlayerLoop < iPlayers; iPlayerLoop++)
		{
			CvPlayerAI& kPlayer = GET_PLAYER((PlayerTypes)iPlayerLoop);
			if(!kPlayer.isAlive() || !GET_TEAM(Team()).isAtWar(kPlayer.getTeam()))
				continue;
			int iLoop = 0;
			for(const CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
			{
				std::vector<CvPlot*> vpPlots;
				if(Owner().KnowsCity(*pCity))
					AddRing(*pCity->plot(), 0, GetCityRange(*pCity), vpPlots);
				for(size_t i = 0; i < vpPlots.size(); i++)
				{
					vbUnderFire[vpPlots[i]->GetPlotIndex()] = true;
				}
			}
		}
	}
	return vbUnderFire[kPlot.GetPlotIndex()];
}

//	--------------------------------------------------------------------------------
/// Is there room for this unit on a plot? As many fit there as its limit allows. Nobody knows who stands in the fog, so there may be room
bool HasRoom(const CvPlot& kPlot, const CvUnit& kUnit)
{
	if(!SeesPlot(kPlot))
		return true;
	if(Rules().bGoesAnywhere)
		return kPlot.getNumFriendlyUnitsOfType(&kUnit) < kPlot.getUnitLimit() + (kUnit.atPlot(kPlot) ? 1 : 0);

	// The engine's count also tests embarkation and includes invisible neutral units.
	int iFree = kPlot.getUnitLimit();
	for(int i = 0; i < kPlot.getNumUnits(); i++)
	{
		const CvUnit* pOther = kPlot.getUnitByIndex(i);
		if(pOther == NULL || pOther == &kUnit || !Sees(*pOther) || pOther->isDelayedDeath() || pOther->isCargo() || GET_TEAM(Team()).isAtWar(pOther->getTeam()))
			continue;
		if(pOther->getOwner() != Player() || pOther->AreUnitsOfSameType(kUnit, kPlot.isWater() && !IsShip(kUnit)))
			iFree--;
	}
	return iFree > 0;
}

//	--------------------------------------------------------------------------------
/// Can such a unit go this way, as far as the owner knows? With bCross also over the sea if it is somebody on land
static bool IsOnWay(const CvUnit& kUnit, const CvPlot& kPlot, bool bCross)
{
	if(!Rules().bGoesAnywhere)
	{
		// canEnterTerrain also tests present borders, roads and transports. Here only the known
		// map and the unit's own capabilities count. The actual order still needs a legal path.
		if(!MayPass(kUnit, kPlot) || kUnit.IsImmobile())
			return false;
		if(KnownCity(kPlot))
			return true;
		if(kPlot.isWater() ? (!kPlot.isShallowWater() || (!IsShip(kUnit) && (!bCross || !kUnit.CanEverEmbark()))) : IsShip(kUnit))
			return false;
#if defined(MOD_PATHFINDER_CROSS_ICE)
		if(kPlot.isIce() && kUnit.canCrossIce())
			return true;
#endif
		if(kPlot.isImpassable() && !kUnit.canMoveImpassable() && !kUnit.canMoveAllTerrain())
			return false;
		if(kPlot.isMountain() && !kUnit.IsHoveringUnit() && !kUnit.canMoveAllTerrain()
#if defined(MOD_PATHFINDER_CROSS_MOUNTAINS)
		    && !kUnit.canCrossMountains()
#endif
#if defined(MOD_GLOBAL_ALPINE_PASSES)
		    && !(MOD_GLOBAL_ALPINE_PASSES && KnownRoad(kPlot))
#endif
		    )
			return false;
		return kUnit.getImpassableCount() == 0 || KnownRoad(kPlot) || (!kUnit.isTerrainImpassable(kPlot.getTerrainType())
		    && (kPlot.getFeatureType() == NO_FEATURE || !kUnit.isFeatureImpassable(kPlot.getFeatureType())));
	}
	if(kPlot.isCity())
		return MayPass(kUnit, kPlot);
	// The leader's ship may be able to cross the ocean, but the others cannot follow it there
	return (IsShip(kUnit) ? kPlot.isShallowWater() : (bCross || !kPlot.isWater())) && kUnit.canEnterTerrain(kPlot, bCross ? CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE : 0) && MayPass(kUnit, kPlot);
}

//	--------------------------------------------------------------------------------
/// The way from every plot to the closest of these places for such a unit, in half moves, or -1 = there is none or it is too long.
/// Optionally rather around plots where there is no room, or also over the sea for somebody on land
static void MeasureWay(const std::vector<int>& viPlaces, const CvUnit& kUnit, int iMaxCost, std::vector<int>& viCosts, bool bAround = false, bool bCross = false, bool bLandOnly = false)
{
	CvMap& kMap = GC.getMap();
	viCosts.assign(kMap.numPlots(), -1);
	static std::vector<std::vector<int> > vviOpen;					// plots by cost, kept because so many lists take long to build
	vviOpen.resize(max((int)vviOpen.size(), iMaxCost + 1));
	for(size_t i = 0; i < vviOpen.size(); i++)
	{
		vviOpen[i].clear();
	}
	for(size_t i = 0; i < viPlaces.size(); i++)
	{
		const CvPlot* pSeed = kMap.plotByIndex(viPlaces[i]);
		if(pSeed != NULL && Knows(*pSeed) && (Rules().bGoesAnywhere || IsOnWay(kUnit, *pSeed, bCross)))
			vviOpen[0].push_back(viPlaces[i]);
	}
	for(int iCost = 0; iCost <= iMaxCost; iCost++)
	{
		for(size_t i = 0; i < vviOpen[iCost].size(); i++)
		{
			const CvPlot& kPlot = *kMap.plotByIndex(vviOpen[iCost][i]);
			if(viCosts[kPlot.GetPlotIndex()] >= 0)
				continue;
			viCosts[kPlot.GetPlotIndex()] = iCost;
			if(iCost > 0 && ForeignCity(kPlot))
				continue;

			int iNextCost = iCost + COST_FLAT;
			if(!IsShip(kUnit) && !KnownCity(kPlot))
			{
				if(KnownRoad(kPlot))
					iNextCost = iCost + COST_ROAD;
				else if(kPlot.isRoughGround() && !kUnit.ignoreTerrainCost() &&
					(kPlot.isHills() || kPlot.isMountain() || !kUnit.IsIgnoreFeatureCost(kPlot.getFeatureType())))
					iNextCost = iCost + COST_ROUGH;
			}
			if(IsUnderFire(kPlot))
				iNextCost += COST_UNDER_FIRE;
			if(HasEnemyInSight(kPlot) || (bAround && !HasRoom(kPlot, kUnit)))
				iNextCost += COST_IN_THE_WAY;
			for(int iDirection = 0; iNextCost <= iMaxCost && iDirection < NUM_DIRECTION_TYPES; iDirection++)
			{
				const CvPlot* pNext = plotDirection(kPlot.getX(), kPlot.getY(), (DirectionTypes)iDirection);
				if(pNext == NULL || !Knows(*pNext) || (bLandOnly && pNext->isWater()))
					continue;
				int& iKnown = viCosts[pNext->GetPlotIndex()];		// or -2 minus the cost of the shortest way so far
				const int iStepCost = iNextCost + ((bCross && pNext->isWater() != kPlot.isWater()) ? COST_EMBARK : 0);
				if(iKnown >= 0 || iStepCost > iMaxCost || (iKnown < -1 && iStepCost >= -2 - iKnown) || (iKnown == -1 && !IsOnWay(kUnit, *pNext, bCross)))
					continue;
				iKnown = -2 - iStepCost;
				vviOpen[iStepCost].push_back(pNext->GetPlotIndex());
			}
		}
	}
}

//	--------------------------------------------------------------------------------
/// So much may the way from a base to a city cost if this is the range. A city that is close but a long way round is far away
int GetMaxCost(int iRange)
{
	return 2 * COST_FLAT * iRange;
}

//	--------------------------------------------------------------------------------
/// No way that they go is longer than this
int GetMaxCost()
{
	return GetMaxCost(Rules().iMaxRange);
}

//	--------------------------------------------------------------------------------
/// Are there terrains or features on its ways that only this unit cannot enter? The deep ocean does not count for ships, because nobody's ways
/// lead there (MeasureWay). Otherwise hardly two of the early ones would share theirs
static bool HasImpassable(const CvUnit& kUnit)
{
	const bool bDeep = IsShip(kUnit) && kUnit.isTerrainImpassable((TerrainTypes)GC.getDEEP_WATER_TERRAIN());
	return kUnit.getImpassableCount() > (bDeep ? 1 : 0);
}

//	--------------------------------------------------------------------------------
/// Share a cost map only when the movement rules used by MeasureWay agree.
static std::vector<int> WayProfile(const CvUnit& kUnit)
{
	std::vector<int> viProfile;
	viProfile.reserve(16);
	viProfile.push_back(kUnit.getDomainType());
	viProfile.push_back(kUnit.isEmbarked());
	viProfile.push_back(kUnit.ignoreTerrainCost());
	viProfile.push_back(kUnit.IsImmobile());
	viProfile.push_back(kUnit.IsHoveringUnit());
	viProfile.push_back(kUnit.canMoveImpassable());
	viProfile.push_back(kUnit.canMoveAllTerrain());
#if defined(MOD_PATHFINDER_CROSS_MOUNTAINS)
	viProfile.push_back(kUnit.canCrossMountains());
#endif
#if defined(MOD_PATHFINDER_CROSS_ICE)
	viProfile.push_back(kUnit.canCrossIce());
#endif
	// Two units on the same ground need not have the same right of passage.
	if(!Rules().bGoesAnywhere)
	{
		viProfile.push_back(kUnit.isRivalTerritory());
		viProfile.push_back(kUnit.IsAngerFreeUnit());
		viProfile.push_back(kUnit.isAlwaysHostile(*kUnit.plot()));
#if defined(MOD_VOTING_NEW_EFFECT_FOR_SP)
		// Inside a protected city-state the unit's combat owner can change (canEnterTerritory asks isEnemy).
		const PlayerTypes eHere = kUnit.plot()->getOwner();
		viProfile.push_back(eHere != NO_PLAYER && GET_PLAYER(eHere).isMinorCiv() ? eHere : NO_PLAYER);
#endif
	}
	// Special impassability rules can also depend on tech exceptions and transports.
	viProfile.push_back(HasImpassable(kUnit) ? kUnit.GetID() : -1);
	for(int i = 0; i < GC.getNumFeatureInfos(); i++)
	{
		if(kUnit.IsIgnoreFeatureCost((FeatureTypes)i))
			viProfile.push_back(i);
	}
	return viProfile;
}

//	--------------------------------------------------------------------------------
/// References remain valid while other goals are inserted during the army's turn.
const std::vector<int>& GetWay(const CvUnit& kUnit, const CvPlot& kGoal)
{
	const bool bCross = MustCross(kUnit, kGoal);
	std::vector<int> viProfile = WayProfile(kUnit);
	viProfile.push_back(bCross ? -2 : -1);							// no feature
	std::vector<int>& viCosts = Turn().mWays[std::make_pair(kGoal.GetPlotIndex(), viProfile)];
	if(viCosts.empty())
		MeasureWay(std::vector<int>(1, kGoal.GetPlotIndex()), kUnit, GetMaxCost(), viCosts, false, bCross);
	return viCosts;
}

//	--------------------------------------------------------------------------------
/// The ways to these places for these units, with bCross also those over the sea for the troops on land
void MeasureWays(const std::vector<int>& viPlaces, const std::vector<int>& viUnits, Ways& kWays, bool bCross)
{
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viUnits[i]);
		if(pUnit == NULL || !kWays.aviCosts[IsShip(*pUnit) ? 1 : 0].empty() || (!IsShip(*pUnit) && (bCross ? !pUnit->CanEverEmbark() : pUnit->isEmbarked())))
			continue;
		MeasureWay(viPlaces, *pUnit, GetMaxCost(), kWays.aviCosts[IsShip(*pUnit) ? 1 : 0], false, bCross && !IsShip(*pUnit));
	}
}

//	--------------------------------------------------------------------------------
/// The unit in the middle of an army, on land or at sea, and optionally how many of them there are. The army may have none
static const CvUnit* FindMiddle(const std::vector<int>& viUnits, bool bShips, int* piCount = NULL)
{
	const CvUnit* pBest = NULL;
	int iBestSum = MAX_INT;
	int iCount = 0;
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viUnits[i]);
		if(pUnit == NULL || IsShip(*pUnit) != bShips)
			continue;
		iCount++;
		int iSum = 0;
		for(size_t j = 0; j < viUnits.size(); j++)
		{
			const CvUnit* pOther = FindUnit(viUnits[j]);
			if(pOther != NULL && IsShip(*pOther) == bShips)
				iSum += DistanceTo(*pUnit, *pOther->plot());
		}
		if(iSum < iBestSum)
		{
			iBestSum = iSum;
			pBest = pUnit;
		}
	}
	if(piCount != NULL)
		*piCount = iCount;
	return pBest;
}

//	--------------------------------------------------------------------------------
/// The ways to where the army of a campaign stands
void MeasureWaysOfArmy(const CvFieldArmy& kArmy, Ways& kWays, bool bCross)
{
	std::vector<int> viArmy = kArmy.viUnits;
	viArmy.push_back(LeaderOf(kArmy));
	for(int iSea = 0; iSea <= 1; iSea++)
	{
		const CvUnit* pMiddle = FindMiddle(viArmy, iSea == 1);
		if(pMiddle != NULL)
			MeasureWays(std::vector<int>(1, pMiddle->plot()->GetPlotIndex()), std::vector<int>(1, pMiddle->GetID()), kWays, bCross);
	}
}

//	--------------------------------------------------------------------------------
/// Follow the way from a city back to the troops until they can meet there, far enough away from it and not within range of another one
static int FindMeetingPlot(const std::vector<int>& viCosts, const CvPlot& kCity)
{
	const int iDistance = Rules().iMeetingDistance;
	const CvPlot* pPlot = &kCity;
	while(pPlot != NULL && viCosts[pPlot->GetPlotIndex()] > 0 && (GetDistance(*pPlot, kCity) < iDistance || (IsUnderFire(*pPlot) && GetDistance(*pPlot, kCity) < 2 * iDistance)))
	{
		const CvPlot* pNext = NULL;
		int iBestCost = viCosts[pPlot->GetPlotIndex()];
		for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
		{
			const CvPlot* pLoopPlot = plotDirection(pPlot->getX(), pPlot->getY(), (DirectionTypes)iDirection);
			if(pLoopPlot == NULL || !Knows(*pLoopPlot) || ForeignCity(*pLoopPlot))
				continue;
			const int iCost = viCosts[pLoopPlot->GetPlotIndex()];
			if(iCost >= 0 && iCost < iBestCost)
			{
				iBestCost = iCost;
				pNext = pLoopPlot;
			}
		}
		pPlot = pNext;
	}
	return (pPlot != NULL) ? pPlot->GetPlotIndex() : -1;
}

//	--------------------------------------------------------------------------------
/// Where troops who come over the sea go ashore and meet: on the side of the city that they come from, and better not within its range
static int FindLanding(const std::vector<int>& viCosts, const CvPlot& kCity)
{
	const int iDistance = Rules().iMeetingDistance;
	std::vector<CvPlot*> vpPlots;
	AddRing(kCity, 1, 2 * iDistance, vpPlots);
	int iBest = -1;
	int iBestRate = MAX_INT;
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		const CvPlot& kPlot = *vpPlots[i];
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0 || kPlot.isWater() || kPlot.isCity() || kPlot.isMountain() || kPlot.getArea() != kCity.getArea())
			continue;
		const int iRate = iCost + COST_FLAT * 2 * abs(GetDistance(kPlot, kCity) - iDistance) + (IsUnderFire(kPlot) ? 40 : 0);
		if(iRate < iBestRate)
		{
			iBestRate = iRate;
			iBest = kPlot.GetPlotIndex();
		}
	}
	return iBest;
}

//	--------------------------------------------------------------------------------
static const CvPlot* GetMeetingPlot(const CvFieldArmy& kArmy, const CvUnit& kUnit)
{
	return GC.getMap().plotByIndex(IsShip(kUnit) ? kArmy.iSeaMeeting : kArmy.iLandMeeting);
}

//	--------------------------------------------------------------------------------
/// Does nothing but land lie between two places? However close they are, those who come over the sea have not arrived before they are ashore
bool IsAshore(const CvUnit& kUnit, const CvPlot& kPlot, const CvPlot& kGoal)
{
	return IsShip(kUnit) || kGoal.isWater() || kPlot.getArea() == kGoal.getArea();
}

//	--------------------------------------------------------------------------------
static bool IsAtMeeting(const CvFieldArmy& kArmy, const CvUnit& kUnit)
{
	const CvPlot* pMeeting = GetMeetingPlot(kArmy, kUnit);
	if(pMeeting == NULL || !IsAshore(kUnit, *kUnit.plot(), *pMeeting))
		return false;
	const CvCity* pCity = GET_PLAYER(kArmy.eEnemy).getCity(kArmy.iCityID);
	return DistanceTo(kUnit, *pMeeting) <= 3 || (pCity != NULL && DistanceTo(kUnit, *pCity->plot()) <= Rules().iMeetingDistance);
}

//	--------------------------------------------------------------------------------
//	THE SIEGE OF A CITY
//	--------------------------------------------------------------------------------

/// Hit points that a unit takes from a city with one blow, and optionally what that costs the unit. Only a blow can take a city
static int BlowOn(const CvUnit& kUnit, const CvCity& kCity, int* piTaken = NULL)
{
	if(!kUnit.IsCanAttackWithMove() || kUnit.isEmbarked())
		return 0;
	const int iAttack = Rules().bGoesAnywhere ? max(1, kUnit.GetMaxAttackStrength(kUnit.plot(), kCity.plot(), NULL)) : CityAttackStrength(kUnit, false);
	const int iDefense = max(1, kCity.getStrengthValue());
	if(piTaken != NULL)
		*piTaken = kUnit.getCombatDamage(iDefense, iAttack, Owner().GetKnownDamage(kCity), false, true, false);
	return kUnit.getCombatDamage(iAttack, iDefense, kUnit.getDamage(), false, false, true);
}

//	--------------------------------------------------------------------------------
/// Hit points that a unit takes from a city with one shot. The last one is always left
static int ShotAt(const CvUnit& kUnit, CvCity& kCity)
{
	if(!kUnit.IsCanAttackRanged() || kUnit.isEmbarked())
		return 0;
	return Rules().bGoesAnywhere ? kUnit.GetRangeCombatDamage(NULL, &kCity, false)
	    : ExpectedShot(kUnit, CityAttackStrength(kUnit, true), max(1, kCity.getStrengthValue()), kUnit.getDamage());
}

//	--------------------------------------------------------------------------------
/// As far as the owner knows
static int GetHitPointsLeft(const CvCity& kCity)
{
	return kCity.GetMaxHitPoints() - Owner().GetKnownDamage(kCity);
}

//	--------------------------------------------------------------------------------
/// A civilization cannot see what a city produces or who else besieges it.
static int GetHealing(const CvCity& kCity, int iTurnsAhead)
{
	return Rules().bGoesAnywhere && SeesPlot(*kCity.plot()) ? kCity.GetHealingPerTurn(iTurnsAhead) : GC.getCITY_HIT_POINTS_HEALED_PER_TURN();
}

//	--------------------------------------------------------------------------------
/// Could a siege weapon shoot at the city from here? Not from beside it. Nobody can tell about a clear shot before he sees the city
static bool IsFiringPlace(const CvUnit& kWeapon, const CvPlot& kPlot, const CvPlot& kCity)
{
	const int iDistance = GetDistance(kPlot, kCity);
	return iDistance > 1 && iDistance <= kWeapon.GetRange() && Knows(kPlot) && !kPlot.isWater() && !KnownCity(kPlot)
	    && (!Rules().bGoesAnywhere || !kCity.isVisible(Team()) || kWeapon.canEverRangeStrikeAt(kCity.getX(), kCity.getY(), &kPlot));
}

//	--------------------------------------------------------------------------------
/// In which turn of a siege does a siege weapon shoot for the first time? It goes to its range and sets up before, and each of that takes
/// moves. An army that is still at home begins at the meeting place
static int GetFirstShotTurn(const CvUnit& kWeapon, const CvPlot& kCity, bool bFromMeeting)
{
	const bool bThere = !bFromMeeting && IsFiringPlace(kWeapon, *kWeapon.plot(), kCity);
	const int iMoves = max(1, kWeapon.maxMoves() / GC.getMOVE_DENOMINATOR());
	const int iWay = bThere ? 0 : max(1, (bFromMeeting ? Rules().iMeetingDistance : DistanceTo(kWeapon, kCity)) - kWeapon.GetRange());
	const int iSetUp = (kWeapon.isMustSetUpToRangedAttack() && !(bThere && kWeapon.isSetUpForRangedAttack())) ? 1 : 0;
	return (iWay + iSetUp + iMoves) / iMoves;						// and one move for the shot, rounded up
}

//	--------------------------------------------------------------------------------
/// Is a unit too badly wounded to fight on? Then it waits behind the front, and beside the leader (a king heals it there) it stays until it has
/// recovered. Who is on the march and within range of an enemy city does not stop there, and a siege weapon that can shoot goes on with that.
/// iLeader is the army's leader: whoever asks about many units in a row asks the owner for him once
static bool IsResting(const CvFieldArmy& kArmy, const CvUnit& kUnit, const CvPlot& kCity, int iLeader)
{
	const bool bLeader = kUnit.GetID() == iLeader;
	const int iHealth = HealthOf(kUnit);
	if(iHealth < (bLeader ? Rules().iLeaderRetreatPercent : Rules().iRetreatPercent))
		return bLeader || kArmy.ePhase != CvFieldArmy::PHASE_MARCH || !IsUnderFire(*kUnit.plot());
	if(iHealth >= (bLeader ? Rules().iLeaderReturnPercent : Rules().iReturnPercent))
		return false;
	if(IsSiegeWeapon(kUnit) && IsFiringPlace(kUnit, *kUnit.plot(), kCity))
		return false;
	const CvUnit* pLeader = FindUnit(iLeader);
	return pLeader != NULL && DistanceTo(kUnit, *pLeader->plot()) <= 1 && DistanceTo(kUnit, kCity) > 1 && DistanceTo(*pLeader, kCity) <= 2 * Rules().iMeetingDistance;
}

//	--------------------------------------------------------------------------------
/// The same for one unit
static bool IsResting(const CvFieldArmy& kArmy, const CvUnit& kUnit, const CvPlot& kCity)
{
	return IsResting(kArmy, kUnit, kCity, LeaderOf(kArmy));
}

// One who storms a city
struct Stormer
{
	int iBlow;			// hit points that a blow takes from the city
	int iTaken;			// and from him
	int iHitPoints;
	int iMinHitPoints;	// he stops at that

	bool operator<(const Stormer& kOther) const { return iBlow > kOther.iBlow; }
};

// What an army can do to a city
struct Forces
{
	int aiPlaces[2];							// how many find a place beside the city on land and at sea
	std::vector<Stormer> avStormers[2];			// the strongest first
	int iShots;									// hit points that archers and the like take from it in every turn
	std::vector<std::pair<int, int> > vWeapons;	// siege weapons: turn of the first shot, and hit points that each shot takes
	int iFree;									// share of them that the other defenders do not keep busy, in percent
	int iFreeWeapons;							// and of the siege weapons who are not in their places yet. They stand behind the others
};

//	--------------------------------------------------------------------------------
/// In how many turns do they take a city if they do not strike before this turn, unless it falls then?
static int SimulateSiege(Forces kForces, const CvCity& kCity, int iMarchTurns, int iStormFrom)
{
	int iLeft = GetHitPointsLeft(kCity);
	for(int i = 0; i < iMarchTurns && iLeft < kCity.GetMaxHitPoints(); i++)
		iLeft = min(kCity.GetMaxHitPoints(), iLeft + GetHealing(kCity, i));
	for(int iTurn = 1; iTurn <= 2 * Rules().iSiegeTurns; iTurn++)
	{
		int iWeapons = 0;
		for(size_t i = 0; i < kForces.vWeapons.size(); i++)
		{
			// Those who can shoot now stand well already
			const int iFirstShot = kForces.vWeapons[i].first;
			if(iTurn >= iFirstShot)
				iWeapons += kForces.vWeapons[i].second * (iFirstShot <= 1 ? 100 : kForces.iFreeWeapons) / 100;
		}
		int iStrongest = 0;					// one of them always gets through to a city that siege weapons have shot to pieces
		int iAll = kForces.iShots;			// if they spare nobody
		int iCareful = kForces.iShots;
		for(int iSea = 0; iSea <= 1; iSea++)
		{
			int iAllPlaces = kForces.aiPlaces[iSea];
			int iCarefulPlaces = kForces.aiPlaces[iSea];
			for(size_t i = 0; i < kForces.avStormers[iSea].size(); i++)
			{
				Stormer& kStormer = kForces.avStormers[iSea][i];
				if(kStormer.iHitPoints > 0 && iAllPlaces-- > 0)
				{
					iAll += kStormer.iBlow;
					iStrongest = max(iStrongest, kForces.vWeapons.empty() ? 0 : kStormer.iBlow);
				}
				if(iTurn >= iStormFrom && kStormer.iHitPoints - kStormer.iTaken >= kStormer.iMinHitPoints && iCarefulPlaces-- > 0)
				{
					iCareful += kStormer.iBlow;
					kStormer.iHitPoints -= kStormer.iTaken;
				}
			}
		}
		if(max(iAll * kForces.iFree / 100, iStrongest) + iWeapons >= iLeft)
			return iTurn;
		const int iProgress = iCareful * kForces.iFree / 100 + iWeapons - GetHealing(kCity, iMarchTurns + iTurn - 1);
		if(iProgress <= 0 && iTurn >= iStormFrom)
			return NEVER;
		iLeft = min(iLeft - iProgress, kCity.GetMaxHitPoints());
	}
	return NEVER;
}

//	--------------------------------------------------------------------------------
/// Can this ship reach the city and find a place to help? The middle ship's way alone says nothing about its right of passage.
/// A close blow needs a place beside the city. For a shot (positive range) there may still be room behind the others
static bool HasShipPlace(const CvUnit& kShip, const CvPlot& kCity, const Ways& kWays, int iRange)
{
	const std::vector<int>& viFromShips = kWays.aviCosts[1];
	if(viFromShips.empty() || viFromShips[kCity.GetPlotIndex()] < 0)
		return false;
	const std::vector<int>& viToCity = GetWay(kShip, kCity);
	if(viToCity[kShip.plot()->GetPlotIndex()] < 0)
		return false;

	std::vector<CvPlot*> vpPlots;
	AddRing(kCity, 1, max(1, iRange), vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		const CvPlot& kPlot = *vpPlots[i];
		const int iPlot = kPlot.GetPlotIndex();
		if(viFromShips[iPlot] < 0 || viToCity[iPlot] < 0 || !Knows(kPlot) || !kPlot.isWater() || KnownCity(kPlot) || HasEnemyInSight(kPlot) || !HasRoom(kPlot, kShip))
			continue;
		return true;	// range and domain are known; the shot itself checks the line of sight
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// A soldier must be able to walk from the beach to the city without embarking again. Use the ground
/// rules even when measuring from a transport. The separate key shares the search with the preview in MarchTo
static const std::vector<int>& InlandWay(const CvUnit& kUnit, const CvPlot& kCity)
{
	std::vector<int> viProfile = WayProfile(kUnit);
	viProfile.push_back(-3);
	std::vector<int>& viInland = Turn().mWays[std::make_pair(kCity.GetPlotIndex(), viProfile)];
	if(viInland.empty())
		MeasureWay(std::vector<int>(1, kCity.GetPlotIndex()), kUnit, GetMaxCost(), viInland, false, true, true);
	return viInland;
}

//	--------------------------------------------------------------------------------
/// A column's middle may reach the objective even when the only soldier who could take it cannot.
static bool CanJoinSiege(const CvFieldArmy& kArmy, const CvUnit& kUnit, const CvPlot& kCity)
{
	if(!kArmy.HasUnit(kUnit.GetID()) || !kUnit.IsCombatUnit() || kUnit.IsImmobile() || kUnit.isCargo())
		return false;
	if(IsShip(kUnit))
		return Rules().bCoastalSupport;	// HasShipPlace checks the ship's own route
	if((kUnit.isEmbarked() || kUnit.getArea() != kCity.getArea()) && (!IsLanding(kArmy) || !kUnit.CanEverEmbark()))
		return false;
	const int iHere = kUnit.plot()->GetPlotIndex();
	if(kArmy.ePhase == CvFieldArmy::PHASE_MARCH && (kArmy.iLandMeeting != -1 || IsLanding(kArmy)))
	{
		const CvPlot* pMeeting = GetMeetingPlot(kArmy, kUnit);
		if(pMeeting == NULL || GetWay(kUnit, *pMeeting)[iHere] < 0)
			return false;
		if(IsLanding(kArmy))
			return InlandWay(kUnit, kCity)[pMeeting->GetPlotIndex()] >= 0;
	}
	return GetWay(kUnit, kCity)[iHere] >= 0;
}

//	--------------------------------------------------------------------------------
/// In how many turns would these units take a city? Only so many of them find a place beside it, each blow costs them hit points, its
/// other defenders keep some of them busy, and it heals every turn. Siege weapons need some turns before they shoot, and are no help against
/// the defenders. With them the others may save their strength until the city is weak enough
int EstimateSiege(const CvFieldArmy& kArmy, const std::vector<int>& viUnits, CvCity& kCity, const Ways& kWays, int iMarchTurns)
{
	if(IsLanding(kArmy) && !GetWaysTo(kArmy, kCity, kWays))
		return NEVER;
	Forces kForces = Forces();
	for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
	{
		const CvPlot* pPlot = plotDirection(kCity.getX(), kCity.getY(), (DirectionTypes)iDirection);
		if(pPlot == NULL || !Knows(*pPlot))
			continue;
		const int iSea = pPlot->isWater() ? 1 : 0;
		if(!kWays.aviCosts[iSea].empty() && kWays.aviCosts[iSea][pPlot->GetPlotIndex()] >= 0)
			kForces.aiPlaces[iSea] += KnownLimit(*pPlot);
	}

	__int64 iStrength = 0;
	bool bCapture = false;
	const int iLeader = LeaderOf(kArmy);
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viUnits[i]);
		if(pUnit == NULL || IsResting(kArmy, *pUnit, *kCity.plot(), iLeader))
			continue;
		if(!Rules().bGoesAnywhere && !CanJoinSiege(kArmy, *pUnit, *kCity.plot()))
			continue;
		const bool bSupport = Rules().bCoastalSupport && IsShip(*pUnit);
		Stormer kStormer = {0, 0, pUnit->GetCurrHitPoints(), pUnit->GetMaxHitPoints() * MIN_HEALTH / 100};
		kStormer.iBlow = BlowOn(*pUnit, kCity, &kStormer.iTaken);
		int iShot = ShotAt(*pUnit, kCity);
		if(bSupport)
		{
			if(kStormer.iBlow > 0 && !HasShipPlace(*pUnit, *kCity.plot(), kWays, 0))
				kStormer.iBlow = 0;
			if(iShot > 0 && (pUnit->getUnitInfo().IsRangeAttackOnlyInDomain() || !HasShipPlace(*pUnit, *kCity.plot(), kWays, pUnit->GetRange())))
				iShot = 0;
			if(kStormer.iBlow <= 0 && iShot <= 0)
				continue;
		}
		if(IsSiegeWeapon(*pUnit))
		{
			kForces.vWeapons.push_back(std::make_pair(GetFirstShotTurn(*pUnit, *kCity.plot(), iMarchTurns > 0), iShot));
			continue;
		}
		iStrength += StrengthOf(*pUnit);
		bCapture = bCapture || (kStormer.iBlow > 0 && (Rules().bGoesAnywhere || !pUnit->isNoCapture()));
		if(iShot > 0 && pUnit->GetRange() > 1)
		{
			kForces.iShots += iShot;
			continue;
		}
		if(iShot > kStormer.iBlow)
		{
			kStormer.iBlow = iShot;
			kStormer.iTaken = 0;
		}
		kForces.avStormers[IsShip(*pUnit) ? 1 : 0].push_back(kStormer);
	}
	if(!bCapture || iStrength <= 0)
		return NEVER;

	// Those that the army may count, and those that its owner cannot see but has to expect
	const int iSeen = SumStrength(*kCity.plot(), 1, Rules().iDefenseRange, true);
	const __int64 iDefenders = (__int64)iSeen + Owner().GetHiddenDefense(kCity, iSeen);
	kForces.iFree = (int)(max((__int64)0, iStrength - iDefenders) * 100 / iStrength);
	kForces.iFreeWeapons = (kForces.iFree > 0) ? (100 + kForces.iFree) / 2 : 0;
	std::stable_sort(kForces.avStormers[0].begin(), kForces.avStormers[0].end());	// the order counts between those who strike alike
	std::stable_sort(kForces.avStormers[1].begin(), kForces.avStormers[1].end());
	int iTurns = SimulateSiege(kForces, kCity, iMarchTurns, 1);
	for(int iStormFrom = 2; !kForces.vWeapons.empty() && iStormFrom < min(iTurns, 2 * Rules().iSiegeTurns); iStormFrom++)
	{
		iTurns = min(iTurns, SimulateSiege(kForces, kCity, iMarchTurns, iStormFrom));
	}
	return iTurns;
}

//	--------------------------------------------------------------------------------
/// The troops that take part in the siege of a city, with the leader
std::vector<int> GetBesiegers(const CvFieldArmy& kArmy, const CvPlot& kCity)
{
	std::vector<int> viUnits = kArmy.viUnits;
	viUnits.push_back(LeaderOf(kArmy));
	std::vector<int> viBesiegers;
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viUnits[i]);
		if(pUnit != NULL && DistanceTo(*pUnit, kCity) <= 2 * Rules().iMeetingDistance)
			viBesiegers.push_back(viUnits[i]);
	}
	return viBesiegers;
}

//	--------------------------------------------------------------------------------
/// A landing has two adjoining meetings. The soldiers must be able to continue to the objective on foot.
/// On review keep the original pair. The middle soldier may already be there while the last are still at sea
static int FindBeach(const CvFieldArmy& kArmy, const CvCity& kTarget, const Ways& kWays, int& iSea)
{
	iSea = -1;
	const CvPlot& kCity = *kTarget.plot();
	const std::vector<int>& viLand = kWays.aviCosts[0];
	const std::vector<int>& viSea = kWays.aviCosts[1];
	if(viLand.empty() || viLand[kCity.GetPlotIndex()] < 0 || viSea.empty())
		return -1;
	const CvUnit* pLand = FindMiddle(kArmy.viUnits, false);
	const CvUnit* pShip = FindMiddle(kArmy.viUnits, true);
	if(pLand == NULL || pShip == NULL || !CanEscort(*pShip))
		return -1;

	const bool bNew = kArmy.iLandMeeting == -1 && kArmy.iSeaMeeting == -1;
	const std::vector<int>& viInland = InlandWay(*pLand, kCity);

	std::vector<CvPlot*> vpPlots;
	if(bNew)
		AddRing(kCity, 1, Rules().iMaxRange, vpPlots);
	else if(CvPlot* pMeeting = GC.getMap().plotByIndex(kArmy.iLandMeeting))
		vpPlots.push_back(pMeeting);

	int iBest = -1;
	int iBestRate = MAX_INT;
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		const CvPlot& kPlot = *vpPlots[i];
		const int iLand = kPlot.GetPlotIndex();
		if(viLand[iLand] < 0 || viInland[iLand] < 0 || !Knows(kPlot) || KnownCity(kPlot) || kPlot.isWater() || kPlot.isMountain()
		    || kPlot.getArea() != kCity.getArea() || HasEnemyInSight(kPlot) || (bNew && !HasRoom(kPlot, *pLand)))
			continue;
		for(int iDir = 0; iDir < NUM_DIRECTION_TYPES; iDir++)
		{
			const CvPlot* pWater = plotDirection(kPlot.getX(), kPlot.getY(), (DirectionTypes)iDir);
			if(pWater == NULL || (!bNew && pWater->GetPlotIndex() != kArmy.iSeaMeeting))
				continue;
			const int iWater = pWater->GetPlotIndex();
			if(viSea[iWater] < 0 || viLand[iWater] < 0 || !Knows(*pWater) || !pWater->isShallowWater()
			    || pWater->getArea() != pShip->plot()->getArea() || HasEnemyInSight(*pWater) || (bNew && !HasRoom(*pWater, *pShip)))
				continue;
			if(viLand[iWater] + COST_EMBARK + COST_FLAT + viInland[iLand] > GetMaxCost())
				continue;
			const int iRate = viLand[iWater] + viSea[iWater] + viInland[iLand] + (IsUnderFire(kPlot) ? 40 : 0)
			    + COST_FLAT * abs(GetDistance(kPlot, kCity) - Rules().iMeetingDistance);
			if(iRate < iBestRate)
			{
				iBestRate = iRate;
				iBest = iLand;
				iSea = iWater;
			}
		}
	}
	return iBest;
}

//	--------------------------------------------------------------------------------
/// A fleet must still have a close attacker with a route of its own
static bool CanTakeFromSea(const CvFieldArmy& kArmy, const CvCity& kCity)
{
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pShip = FindUnit(kArmy.viUnits[i]);
		if(pShip != NULL && CanEscort(*pShip) && pShip->IsCanAttackWithMove() && !pShip->isNoCapture()
		    && GetWay(*pShip, *kCity.plot())[pShip->plot()->GetPlotIndex()] >= 0)
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// How can the army get to this city? Its leader has to be able to go along
int GetWaysTo(const CvFieldArmy& kArmy, const CvCity& kCity, const Ways& kWays)
{
	const int iPlot = kCity.plot()->GetPlotIndex();
	const bool bSea = !kWays.aviCosts[1].empty() && kWays.aviCosts[1][iPlot] >= 0;
	const bool bLand = !kWays.aviCosts[0].empty() && kWays.aviCosts[0][iPlot] >= 0;
	if(IsLanding(kArmy))
	{
		if(!bLand)
			return 0;
		if(IsOverseas(kArmy, kCity))
		{
			int iSea = -1;
			return FindBeach(kArmy, kCity, kWays, iSea) >= 0 ? GO_BY_LAND | GO_BY_SEA : 0;
		}
	}
	else if(Owner().IsSeaArmy(kArmy))
		return bSea && (!Rules().bNavalInvasion || CanTakeFromSea(kArmy, kCity)) ? GO_BY_SEA : 0;
	return bLand ? (GO_BY_LAND | (bSea ? GO_BY_SEA : 0)) : 0;
}

//	--------------------------------------------------------------------------------
/// Turns that the march to a city takes if nobody holds them up. Most troops have two moves, and most ships three
int GetMarchTurns(const CvFieldArmy& kArmy, const CvCity& kCity, const Ways& kWays)
{
	const bool bSea = Owner().IsSeaArmy(kArmy);
	return kWays.aviCosts[bSea ? 1 : 0][kCity.plot()->GetPlotIndex()] / (COST_FLAT * (bSea ? 3 : 2));
}

//	--------------------------------------------------------------------------------
/// A king decides for his army. Where there is no leader the land column and its last stragglers count
bool IsOverseas(const CvFieldArmy& kArmy, const CvCity& kCity)
{
	const CvUnit* pLeader = FindUnit(LeaderOf(kArmy));
	if(pLeader != NULL || !Rules().bNavalInvasion)
		return pLeader != NULL && MustCross(*pLeader, *kCity.plot());
	const CvUnit* pMiddle = FindMiddle(kArmy.viUnits, false);
	if(pMiddle == NULL)
		return false;
	if(MustCross(*pMiddle, *kCity.plot()))
		return true;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(kArmy.viUnits[i]);
		if(pUnit != NULL && !IsShip(*pUnit) && (pUnit->isEmbarked() || MustCross(*pUnit, *kCity.plot())))
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Send the army of a campaign to a city
void MarchTo(CvFieldArmy& kArmy, const CvCity& kCity, const Ways& kWays)
{
	const int iTurn = GC.getGame().getGameTurn();
	const bool bLanding = IsLanding(kArmy);
	const int iGo = bLanding ? (GO_BY_LAND | GO_BY_SEA) : GetWaysTo(kArmy, kCity, kWays);
	kArmy.ePhase = CvFieldArmy::PHASE_MARCH;
	kArmy.eEnemy = kCity.getOwner();
	kArmy.iCityID = kCity.GetID();
	if(iGo == 0 && Rules().bNavalInvasion)
	{
		kArmy.viUnits.clear();
		return;
	}
	if(bLanding)
	{
		int iSea = -1;
		kArmy.iLandMeeting = FindBeach(kArmy, kCity, kWays, iSea);
		kArmy.iSeaMeeting = iSea;
		if(kArmy.iLandMeeting < 0)
		{
			kArmy.viUnits.clear();
			return;
		}
	}
	else
	{
		kArmy.iLandMeeting = (iGo & GO_BY_LAND) ? FindMeetingPlot(kWays.aviCosts[0], *kCity.plot()) : -1;
		if(!Rules().bNavalInvasion && IsOverseas(kArmy, kCity) && (iGo & GO_BY_LAND))
		{
			const int iLanding = FindLanding(kWays.aviCosts[0], *kCity.plot());
			if(iLanding >= 0)
				kArmy.iLandMeeting = iLanding;
		}
		kArmy.iSeaMeeting = (iGo & GO_BY_SEA) ? FindMeetingPlot(kWays.aviCosts[1], *kCity.plot()) : -1;
	}
	kArmy.iPhaseTurn = iTurn;
	kArmy.iMeetingTurn = -1;
	// They have to fight their way there, but whoever needs longer than this is stuck
	kArmy.iMarchUntil = iTurn + 2 * GetMarchTurns(kArmy, kCity, kWays) + 5;
	for(size_t i = kArmy.viUnits.size(); i-- > 0;)
	{
		const CvUnit* pUnit = FindUnit(kArmy.viUnits[i]);
		if(pUnit == NULL || !(iGo & (IsShip(*pUnit) ? GO_BY_SEA : GO_BY_LAND)))
			kArmy.viUnits.erase(kArmy.viUnits.begin() + i);
	}
}

//	--------------------------------------------------------------------------------
/// Are siege weapons still on their way to the meeting place with whom the city would fall sooner than without them?
static bool NeedsMissingWeapons(const CvFieldArmy& kArmy)
{
	CvCity* pCity = GetTarget(kArmy);
	std::vector<int> viThere(1, LeaderOf(kArmy));
	std::vector<int> viMissing;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit& kUnit = *FindUnit(kArmy.viUnits[i]);
		if(IsAtMeeting(kArmy, kUnit))
			viThere.push_back(kUnit.GetID());
		else if(IsSiegeWeapon(kUnit) && GetMeetingPlot(kArmy, kUnit) != NULL && GetWay(kUnit, *GetMeetingPlot(kArmy, kUnit))[kUnit.plot()->GetPlotIndex()] >= 0)
			viMissing.push_back(kUnit.GetID());
	}
	if(pCity == NULL || viMissing.empty() || kArmy.eStrategy != CvFieldArmy::STRATEGY_INVADE)
		return false;
	Ways kWays;
	MeasureWaysOfArmy(kArmy, kWays, IsOverseas(kArmy, *pCity));
	const int iWithout = EstimateSiege(kArmy, viThere, *pCity, kWays);
	viThere.insert(viThere.end(), viMissing.begin(), viMissing.end());
	return EstimateSiege(kArmy, viThere, *pCity, kWays) < iWithout;
}

//	--------------------------------------------------------------------------------
/// Have enough of the troops come to the meeting place? They do not wait long for the last ones. The leader keeps to the middle of his army,
/// so once he is there, they do not wait long either: who has not come by then is stuck behind others. They only wait longer for siege
/// weapons that they need
bool HasGathered(CvFieldArmy& kArmy)
{
	const int iTurn = GC.getGame().getGameTurn();
	// An elapsed deadline cannot land a transport or put an absent fleet in position.
	if(IsLanding(kArmy) || (Rules().bNavalInvasion && Owner().IsSeaArmy(kArmy)))
	{
		const CvCity* pCity = GetTarget(kArmy);
		if(pCity == NULL || IsOverseas(kArmy, *pCity))
			return false;
		// The escort's job ends on the beach. A ship held offshore must not delay the land
		// attack once every soldier is ashore and in position. A fleet still assembles at sea.
		bool bReady = false;
		for(size_t i = 0; i < kArmy.viUnits.size(); i++)
		{
			const CvUnit* pUnit = FindUnit(kArmy.viUnits[i]);
			if(pUnit == NULL || pUnit->isEmbarked())
				return false;
			if(IsLanding(kArmy) && IsShip(*pUnit))
				continue;
			if(!IsAtMeeting(kArmy, *pUnit))
				return false;
			const CvPlot* pMeeting = GetMeetingPlot(kArmy, *pUnit);
			if(pMeeting == NULL || pMeeting->isWater() != IsShip(*pUnit) || pUnit->plot()->getArea() != pMeeting->getArea())
				return false;
			bReady = true;
		}
		return bReady;
	}
	int iArrived = 0;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		if(IsAtMeeting(kArmy, *FindUnit(kArmy.viUnits[i])))
			iArrived++;
	}
	// Others may have left home long after them
	const int iUnits = (int)kArmy.viUnits.size();
	const int iEnough = (kArmy.eStrategy == CvFieldArmy::STRATEGY_INVADE) ? Rules().iInvadeMinUnits : Rules().iRaidMinUnits;
	const CvUnit* pLeader = FindUnit(LeaderOf(kArmy));
	if(kArmy.iMeetingTurn < 0 && (iArrived >= min((iUnits + 1) / 2, iEnough) || (pLeader != NULL && IsAtMeeting(kArmy, *pLeader))))
		kArmy.iMeetingTurn = iTurn;
	if(iArrived == iUnits || iTurn >= kArmy.iMarchUntil)
		return true;
	return kArmy.iMeetingTurn >= 0 && iTurn >= kArmy.iMeetingTurn + ScaledTurns(Rules().iMeetingTurns) && !NeedsMissingWeapons(kArmy);
}

//	--------------------------------------------------------------------------------
void SetPhase(CvFieldArmy& kArmy, CvFieldArmy::Phase ePhase)
{
	kArmy.ePhase = ePhase;
	kArmy.iPhaseTurn = GC.getGame().getGameTurn();
}

//	--------------------------------------------------------------------------------
/// Strike the fallen off the list of the troops
void RemoveFallen(CvFieldArmy& kArmy)
{
	std::vector<int>& viUnits = kArmy.viUnits;
	for(size_t i = viUnits.size(); i-- > 0;)
	{
		if(FindUnit(viUnits[i]) == NULL)
			viUnits.erase(viUnits.begin() + i);
	}
}

//	--------------------------------------------------------------------------------
//	ORDERS
//	Each of these gives a unit at most one, and tells whether it did. A pointer to the unit or its army may be invalid after that
//	--------------------------------------------------------------------------------

/// A leader on a campaign goes nowhere without his troops
static bool HasCompany(const CvFieldArmy& kArmy, const CvPlot& kPlot)
{
	int iTroops = 0;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(kArmy.viUnits[i]);
		if(pUnit != NULL && DistanceTo(*pUnit, kPlot) <= 2)
			iTroops++;
	}
	return iTroops >= min(3, (int)kArmy.viUnits.size());
}

//	--------------------------------------------------------------------------------
/// Are their own around this place so many that they can afford to lose some hit points in order to get rid of an enemy?
static bool IsSuperior(const CvPlot& kPlace, int iFactor)
{
	return SumStrength(kPlace, 0, 3, false) >= iFactor * SumStrength(kPlace, 0, 2, true);
}

// A way for a unit to strike at somebody
struct Chance
{
	int iScore;
	int iPlot;
	bool bShot;

	bool operator<(const Chance& kOther) const { return (iScore != kOther.iScore) ? iScore > kOther.iScore : iPlot < kOther.iPlot; }
};

//	--------------------------------------------------------------------------------
/// isBetterDefenderThan compares melee defense against this attacker even for
/// a ranged mission. The biggest gun is often behind a guard.
static int DefenseRank(const CvUnit& kDefender, const CvUnit& kAttacker, const CvPlot& kPlot)
{
	const int iDefense = ProjectedDefense(kDefender, kPlot, &kAttacker, false);
	return ::isWorldUnitClass(kDefender.getUnitClassType()) ? iDefense / 2 : iDefense;
}

//	--------------------------------------------------------------------------------
/// Choose a visible opponent without asking the combat resolver to rank hidden defenders.
static const CvUnit* SeenDefender(const CvUnit& kUnit, const CvPlot& kPlot)
{
	if(Rules().bGoesAnywhere)
		return kPlot.getBestDefender(NO_PLAYER, Player(), &kUnit, true).pointer();
	if(!SeesPlot(kPlot))
		return NULL;
	const CvUnit* pBest = NULL;
	int iBest = -1;
	for(int i = 0; i < kPlot.getNumUnits(); i++)
	{
		const CvUnit* pOther = kPlot.getUnitByIndex(i);
		if(!pOther || !Sees(*pOther) || !GET_TEAM(Team()).isAtWar(pOther->getTeam()) || !pOther->IsCombatUnit()
		    || pOther->isDelayedDeath() || pOther->isCargo() || !kPlot.isValidDomainForAction(*pOther))
			continue;
		if(!pBest)
		{
			pBest = pOther;
			continue;
		}
		if(iBest < 0)
			iBest = DefenseRank(*pBest, kUnit, kPlot);
		const int iDefense = DefenseRank(*pOther, kUnit, kPlot);
		if(SPFieldDefense::Prefer(iDefense, pOther->isEmbarked(), iBest, pBest->isEmbarked()))
		{
			pBest = pOther;
			iBest = iDefense;
		}
	}
	return pBest;
}

//	--------------------------------------------------------------------------------
/// A shot can be proposed on visible targets in range. The actual line of fire and any
/// script permission are checked only for the chosen shot.
static bool InRange(const CvUnit& kUnit, const CvPlot& kPlot)
{
	if(Rules().bGoesAnywhere)
		return kUnit.canEverRangeStrikeAt(kPlot.getX(), kPlot.getY());
	return SeesPlot(kPlot) && DistanceTo(kUnit, kPlot) <= kUnit.GetRange()
	    && (!kUnit.getUnitInfo().IsRangeAttackOnlyInDomain() || kUnit.getArea() == kPlot.getArea());
}

//	--------------------------------------------------------------------------------
static bool OrderShot(CvUnit* pUnit, const CvPlot& kPlot)
{
	const FieldOrder kOrder(*pUnit);
	const bool bCity = kPlot.isCity();
	if(kOrder.Actor() == NULL || !pUnit->canRangeStrikeAt(kPlot.getX(), kPlot.getY()))
		return kOrder.Stop();
	pUnit = kOrder.Actor();
	if(pUnit == NULL || !SeesPlot(kPlot) || pUnit->isOutOfAttacks() || (bCity
	    ? GetTarget(*Owner().FindArmyOf(*pUnit)) != kPlot.getPlotCity() : kPlot.isCity() || SeenDefender(*pUnit, kPlot) == NULL))
		return kOrder.Stop();
	pUnit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), kPlot.getX(), kPlot.getY());
	return true;
}

//	--------------------------------------------------------------------------------
/// Strike the best enemy around a place that the unit can reach now, with a shot or a blow. With bCatch it also catches workers and the
/// like, and with bKill it only strikes at those whom it kills
bool Strike(CvUnit* pUnit, const Reach& kReach, const CvPlot& kPlace, int iRange, bool bCatch, bool bKill)
{
	const bool bFight = !pUnit->isOutOfAttacks();
	if(!bFight && !bCatch)
		return false;
	const CvFieldArmy* pArmy = Owner().FindArmyOf(*pUnit);
	const bool bLeader = pArmy != NULL && LeaderOf(*pArmy) == pUnit->GetID();
	const int iMinHitPoints = pUnit->GetMaxHitPoints() * (bLeader ? Rules().iLeaderRetreatPercent : Rules().iStrikeMinPercent) / 100;
	// Those who besiege a city have to clear the way to it, and do not wait until they are twice as strong
	const bool bBesieger = pArmy != NULL && pArmy->eStrategy == CvFieldArmy::STRATEGY_INVADE && pArmy->ePhase == CvFieldArmy::PHASE_ATTACK && pArmy->HasUnit(pUnit->GetID());
	std::vector<Chance> vChances;
	std::vector<CvPlot*> vpPlots;
	AddRing(kPlace, 0, iRange, vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		CvPlot* pPlot = vpPlots[i];
		if(!pPlot->isVisible(Team()) || pPlot->isCity() || pPlot->getNumUnits() == 0 || (bLeader && pArmy->IsActive() && !HasCompany(*pArmy, *pPlot)))
			continue;
		const CvUnit* pDefender = SeenDefender(*pUnit, *pPlot);
		const bool bBlow = kReach.CanAttack(*pPlot) && (Rules().bGoesAnywhere ? pUnit->canMoveOrAttackInto(*pPlot) : IsShip(*pUnit) == pPlot->isWater());
		if(pDefender == NULL)
		{
			const Chance kCatch = {300, pPlot->GetPlotIndex(), false};
			if(bCatch && bBlow && HasPrey(*pPlot))
				vChances.push_back(kCatch);
			continue;
		}
		if(!Rules().bGoesAnywhere && pUnit->IsCityAttackOnly())
			continue;
		for(int iShot = 0; bFight && iShot <= 1; iShot++)
		{
			int iDealt = 0;
			int iTaken = 0;
			if(iShot == 1)
			{
				if(!pUnit->IsCanAttackRanged() || !(Rules().bGoesAnywhere ? pUnit->canRangeStrikeAt(pPlot->getX(), pPlot->getY()) : InRange(*pUnit, *pPlot)))
					continue;
				iDealt = Rules().bGoesAnywhere ? pUnit->GetRangeCombatDamage(pDefender, NULL, false)
				    : ExpectedShot(*pUnit, ProjectedAttack(*pUnit, *pDefender, *pPlot, true),
				        ProjectedDefense(*pDefender, *pPlot, pUnit, true), pUnit->getDamage());
			}
			else
			{
				if(!bBlow || !pUnit->IsCanAttackWithMove())
					continue;
				const int iAttack = Rules().bGoesAnywhere ? max(1, pUnit->GetMaxAttackStrength(pUnit->plot(), pPlot, pDefender))
				    : ProjectedAttack(*pUnit, *pDefender, *pPlot, false);
				const int iDefense = Rules().bGoesAnywhere ? max(1, pDefender->GetMaxDefenseStrength(pPlot, pUnit))
				    : ProjectedDefense(*pDefender, *pPlot, pUnit, false);
				iDealt = pUnit->getCombatDamage(iAttack, iDefense, pUnit->getDamage(), false, false, false);
				iTaken = (Rules().bGoesAnywhere ? pDefender : pUnit)->getCombatDamage(iDefense, iAttack, pDefender->getDamage(), false, false, false);
			}

			// A unit strikes when it wins the exchange, or when there are enough of them to finish what it begins. It never risks its last third
			const bool bKills = iDealt >= pDefender->GetCurrHitPoints();
			if((bKill && !bKills) || (iTaken > 0 && (pUnit->GetCurrHitPoints() - iTaken < iMinHitPoints || (!bKills && iDealt < iTaken && !IsSuperior(*pPlot, bBesieger ? 1 : 2)))))
				continue;
			// The leader does not strike a blow if the others could kill him then. Whoever kills somebody takes his place
			if(bLeader && iShot == 0)
			{
				const CvPlot& kThere = (!bKills && DistanceTo(*pUnit, *pPlot) == 1) ? *pUnit->plot() : *pPlot;
				if(IsDeadly(*pUnit, kThere, pUnit->GetCurrHitPoints() - iTaken, bKills ? pDefender : NULL))
					continue;
			}
			const Chance kChance = {200 + 2 * iDealt - iTaken + (bKills ? 200 : 0), pPlot->GetPlotIndex(), iShot == 1};
			vChances.push_back(kChance);
		}
	}

	std::stable_sort(vChances.begin(), vChances.end());				// a blow before a shot that is worth as much
	for(size_t i = 0; i < vChances.size() && i < 3; i++)
	{
		const CvPlot& kPlot = *GC.getMap().plotByIndex(vChances[i].iPlot);
		if(vChances[i].bShot && !Rules().bGoesAnywhere)
			return OrderShot(pUnit, kPlot);
		if(vChances[i].bShot)
			pUnit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), kPlot.getX(), kPlot.getY());
		else if(!GoTo(pUnit, kPlot))
			continue;
		return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Plunder the trade route or pillage the improvement where the unit stands. The latter also heals it
static bool Plunder(CvUnit* pUnit, PlayerTypes eEnemy)
{
	const CvPlot* pPlot = pUnit->plot();
	if(!Rules().bGoesAnywhere)
	{
		const bool bTrade = HasTrade(*pPlot, IsShip(*pUnit));
		if(!bTrade && (!pUnit->getUnitInfo().IsPillage() || !IsLoot(*pPlot, eEnemy, IsShip(*pUnit))))
			return false;
		const FieldOrder kOrder(*pUnit);
		if(!(bTrade ? pUnit->canPlunderTradeRoute(pPlot, false) : pUnit->canPillage(pPlot)))
			return kOrder.Stop();
		pUnit = kOrder.Actor();
		if(pUnit == NULL || !(bTrade ? HasTrade(*pPlot, IsShip(*pUnit)) : IsLoot(*pPlot, eEnemy, IsShip(*pUnit))))
			return kOrder.Stop();
		pUnit->PushMission(bTrade ? CvTypes::getMISSION_PLUNDER_TRADE_ROUTE() : CvTypes::getMISSION_PILLAGE());
		return true;
	}
	if(pUnit->canPlunderTradeRoute(pPlot, false))
	{
		pUnit->PushMission(CvTypes::getMISSION_PLUNDER_TRADE_ROUTE());
		return true;
	}
	if(IsLoot(*pPlot, eEnemy, IsShip(*pUnit)) && pUnit->canPillage(pPlot))
	{
		pUnit->PushMission(CvTypes::getMISSION_PILLAGE());
		return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Go where there is something to plunder or to catch around a city. With bNow only as far as the unit gets in this turn
static bool GoToLoot(CvUnit* pUnit, const Reach& kReach, const CvCity& kCity, bool bNow)
{
	std::vector<CvPlot*> vpPlots;
	std::vector<int> viLoot;
	AddRing(*kCity.plot(), 1, Rules().iDefenseRange, vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		const CvPlot& kPlot = *vpPlots[i];
		const bool bShip = IsShip(*pUnit);
		if((pUnit->getUnitInfo().IsPillage() && IsLoot(kPlot, kCity.getOwner(), bShip)) || HasTrade(kPlot, bShip) || (kPlot.isVisible(Team()) && kPlot.isWater() == bShip && HasPrey(kPlot)))
			viLoot.push_back(kPlot.GetPlotIndex());
	}
	if(viLoot.empty())
		return false;
	std::vector<int> viCosts;
	if(!bNow)
		MeasureWay(viLoot, *pUnit, MAX_COST_AROUND, viCosts);
	return GoToBest(pUnit, kReach, [&](const CvPlot& kPlot) -> int
	{
		const int iCost = bNow ? (std::find(viLoot.begin(), viLoot.end(), kPlot.GetPlotIndex()) != viLoot.end() ? 0 : -1) : viCosts[kPlot.GetPlotIndex()];
		return (iCost >= 0) ? iCost : MAX_INT;
	});
}

//	--------------------------------------------------------------------------------
/// Storm a city. False = not possible from here
static bool StormCity(CvUnit* pUnit, const CvCity& kCity)
{
	const CvPlot& kPlot = *kCity.plot();
	return !pUnit->isOutOfAttacks() && (Rules().bGoesAnywhere ? pUnit->canMoveOrAttackInto(kPlot) : SeesPlot(kPlot)) && Reach(*pUnit).CanAttack(kPlot) && GoTo(pUnit, kPlot);
}

//	--------------------------------------------------------------------------------
/// Find a place for one of these besiegers. Somebody who has one already may get another one instead
static bool FindPlace(Besiegers& vChosen, size_t iWho, int* piRoom, int& iTried)
{
	for(int iPlace = 0; iPlace < NUM_DIRECTION_TYPES; iPlace++)
	{
		if((vChosen[iWho].iCan & (1 << iPlace)) == 0 || (iTried & (1 << iPlace)) != 0)
			continue;
		iTried |= 1 << iPlace;
		bool bRoom = piRoom[iPlace] > 0;
		if(bRoom)
			piRoom[iPlace]--;
		for(size_t i = 0; !bRoom && i < vChosen.size(); i++)
		{
			bRoom = i != iWho && vChosen[i].iGoal == iPlace && FindPlace(vChosen, i, piRoom, iTried);
		}
		if(bRoom)
		{
			vChosen[iWho].iGoal = iPlace;
			return true;
		}
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// The best of these besiegers for whom there is a place. Whoever stands beside the city keeps his, or with bReplace only if he cannot
/// leave it or nobody better needs it
static Besiegers Choose(Besiegers vBesiegers, const Room& kRoom, bool bReplace)
{
	std::sort(vBesiegers.begin(), vBesiegers.end());
	int aiRoom[NUM_DIRECTION_TYPES];
	for(int iPlace = 0; iPlace < NUM_DIRECTION_TYPES; iPlace++)
	{
		aiRoom[iPlace] = bReplace ? kRoom.aiIfLeft[iPlace] : kRoom.aiFree[iPlace];
	}
	Besiegers vChosen;
	for(size_t i = 0; i < vBesiegers.size(); i++)
	{
		const bool bKeeps = vBesiegers[i].iPlace >= 0 && !(bReplace && vBesiegers[i].bCanLeave);
		vChosen.push_back(vBesiegers[i]);
		vChosen.back().iGoal = bKeeps ? vBesiegers[i].iPlace : -1;
		int iTried = 0;
		if(!bKeeps && !FindPlace(vChosen, vChosen.size() - 1, aiRoom, iTried))
			vChosen.pop_back();
	}
	return vChosen;
}

//	--------------------------------------------------------------------------------
static int SumBlows(const Besiegers& vBesiegers)
{
	int iBlows = 0;
	for(size_t i = 0; i < vBesiegers.size(); i++)
	{
		iBlows += vBesiegers[i].iBlow;
	}
	return iBlows;
}

//	--------------------------------------------------------------------------------
static bool HasLeader(const Besiegers& vBesiegers)
{
	for(size_t i = 0; i < vBesiegers.size(); i++)
	{
		if(vBesiegers[i].bLeader)
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Give these besiegers their places. Where there is no room for them, the weakest of the others who stand there have to leave
static void GivePlaces(Siege& kSiege, const CvPlot& kCity, const Besiegers& vAll, const Besiegers& vChosen, const Room& kRoom)
{
	int aiNeeded[NUM_DIRECTION_TYPES];
	for(int iPlace = 0; iPlace < NUM_DIRECTION_TYPES; iPlace++)
	{
		aiNeeded[iPlace] = -kRoom.aiFree[iPlace];
	}
	std::vector<int> viChosen;
	for(size_t i = 0; i < vChosen.size(); i++)
	{
		const Besieger& kChosen = vChosen[i];
		viChosen.push_back(kChosen.iUnitID);
		kSiege.vStormers.push_back(std::make_pair(kChosen.iUnitID, plotDirection(kCity.getX(), kCity.getY(), (DirectionTypes)kChosen.iGoal)->GetPlotIndex()));
		if(kChosen.iPlace != kChosen.iGoal)
			aiNeeded[kChosen.iGoal]++;
	}
	for(size_t i = vAll.size(); i-- > 0;)
	{
		const Besieger& kOther = vAll[i];
		if(kOther.iPlace >= 0 && kOther.bCanLeave && std::find(viChosen.begin(), viChosen.end(), kOther.iUnitID) == viChosen.end() && aiNeeded[kOther.iPlace]-- > 0)
			kSiege.viLeavers.push_back(kOther.iUnitID);
	}
}

//	--------------------------------------------------------------------------------
/// May the army strike at its city in this turn? Whoever strikes may take it, and the owner may not want it yet. He is asked once for an
/// army in a turn, before its first blow, so that the plan of every stage and every unit agree. iFirstIn is one of those who would strike
static bool MayStormNow(const CvFieldArmy& kArmy, const CvCity& kCity, int iFirstIn)
{
	CvArmyTurn& kTurn = Turn();
	if(kTurn.iStormAnswer < 0)
		kTurn.iStormAnswer = (int)Owner().MayStorm(kArmy, kCity, iFirstIn);
	return kTurn.iStormAnswer == (int)ARMY_STORM;
}

//	--------------------------------------------------------------------------------
/// What should they do in this turn of a siege? A city heals quickly, so blows that fall one at a time are wasted. They gather around it
/// until those who find a place beside it can take it soon. With bBegin somebody can still make room for a better one, above all for the leader
static Siege PlanSiege(const CvFieldArmy& kArmy, CvCity& kCity, bool bBegin)
{
	const CvPlot& kPlace = *kCity.plot();
	Room kRoom;
	int aiPlaces[2] = {0, 0};					// the places on land and at sea
	int aiBlocked[2] = {0, 0};					// those that enemies hold
	for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
	{
		kRoom.aiFree[iDirection] = 0;
		const CvPlot* pPlot = plotDirection(kPlace.getX(), kPlace.getY(), (DirectionTypes)iDirection);
		if(pPlot != NULL && Knows(*pPlot) && !KnownCity(*pPlot) && !pPlot->isImpassable() && !pPlot->isMountain())
		{
			const int iSea = pPlot->isWater() ? 1 : 0;
			if(HasEnemyInSight(*pPlot))
				aiBlocked[iSea]++;
			else
			{
				aiPlaces[iSea] |= 1 << iDirection;
				int iFree = KnownLimit(*pPlot);
				for(int i = 0; (Rules().bGoesAnywhere || SeesPlot(*pPlot)) && i < pPlot->getNumUnits(); i++)
				{
					const CvUnit* pUnit = pPlot->getUnitByIndex(i);
					if(pUnit != NULL && (pUnit->getOwner() == Player() || Sees(*pUnit)) && pUnit->IsCombatUnit() && !pUnit->isDelayedDeath())
						iFree--;
				}
				kRoom.aiFree[iDirection] = max(0, iFree);
			}
		}
		kRoom.aiIfLeft[iDirection] = kRoom.aiFree[iDirection];
	}

	const int iLeader = LeaderOf(kArmy);
	std::vector<int> viUnits = kArmy.viUnits;
	viUnits.push_back(iLeader);
	Besiegers vAll;
	int iShots = 0;								// what siege weapons take from the city in every turn
	bool bWeaponsSoon = false;					// more of them will shoot soon
	int aiCount[2] = {0, 0};
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viUnits[i]);
		if(pUnit == NULL || DistanceTo(*pUnit, kPlace) > Rules().iMeetingDistance + 1)
			continue;
		if(IsLanding(kArmy) && IsShip(*pUnit) && GetWay(*pUnit, kPlace)[pUnit->plot()->GetPlotIndex()] < 0)
			continue;
		Besieger kBesieger;
		kBesieger.iUnitID = pUnit->GetID();
		kBesieger.bLeader = kBesieger.iUnitID == iLeader;
		kBesieger.bCanLeave = pUnit->canMove();
		kBesieger.iPlace = (DistanceTo(*pUnit, kPlace) == 1) ? (int)directionXY(&kPlace, pUnit->plot()) : -1;
		const bool bResting = IsResting(kArmy, *pUnit, kPlace, iLeader);
		if(IsSiegeWeapon(*pUnit) && !bResting)
		{
			const int iFirstShot = GetFirstShotTurn(*pUnit, kPlace, false);
			if(iFirstShot == 1)
				iShots += ShotAt(*pUnit, kCity);
			else if(iFirstShot <= MAX_WAIT_FOR_WEAPONS)
				bWeaponsSoon = true;
		}
		if(bResting || IsSiegeWeapon(*pUnit))
		{
			// He is about to go, and no siege weapon stays beside the city
			if(bBegin && kBesieger.iPlace >= 0 && kBesieger.bCanLeave)
			{
				kRoom.aiFree[kBesieger.iPlace]++;
				kRoom.aiIfLeft[kBesieger.iPlace]++;
			}
			continue;
		}
		int iTaken = 0;
		kBesieger.iBlow = BlowOn(*pUnit, kCity, &iTaken);
		kBesieger.iDamage = max(kBesieger.iBlow, (pUnit->GetRange() == 1) ? ShotAt(*pUnit, kCity) : 0);
		if(kBesieger.iDamage <= 0)
			continue;
		const int iHealthAfter = (pUnit->GetCurrHitPoints() - iTaken) * 100 / max(1, pUnit->GetMaxHitPoints());
		const int iSea = IsShip(*pUnit) ? 1 : 0;
		const int iHere = (kBesieger.iPlace >= 0) ? 1 << kBesieger.iPlace : 0;
		kBesieger.iHealth = HealthOf(*pUnit);
		kBesieger.bCareful = iHealthAfter >= (kBesieger.bLeader ? Rules().iLeaderRetreatPercent : MIN_HEALTH);
		kBesieger.iLater = (iHere != 0) ? iHere : aiPlaces[iSea];
		kBesieger.iNow = kBesieger.iNowIfRoom = 0;
		if(kBesieger.iBlow > 0 && pUnit->canMove() && !pUnit->isOutOfAttacks() && (!kBesieger.bLeader || iHealthAfter >= MIN_LEADER_HEALTH))
		{
			const Reach kReach(*pUnit);
			kBesieger.iNow = (iHere != 0) ? iHere : (kReach.GetPlacesBeside(kPlace) & aiPlaces[iSea]);
			kBesieger.iNowIfRoom = (iHere != 0) ? iHere : (kReach.GetPlacesBeside(kPlace, true) & aiPlaces[iSea]);
		}
		// The leader only goes where the others could not kill him after his blow
		for(int iDirection = 0; kBesieger.bLeader && iDirection < NUM_DIRECTION_TYPES; iDirection++)
		{
			const int iPlace = 1 << iDirection;
			if(((kBesieger.iNow | kBesieger.iNowIfRoom | kBesieger.iLater) & iPlace) == 0)
				continue;
			if(!IsDeadly(*pUnit, *plotDirection(kPlace.getX(), kPlace.getY(), (DirectionTypes)iDirection), pUnit->GetCurrHitPoints() - iTaken))
				continue;
			kBesieger.iNow &= ~iPlace;
			kBesieger.iNowIfRoom &= ~iPlace;
			kBesieger.iLater &= ~iPlace;
		}
		kBesieger.iRate = kBesieger.iCan = 0;
		kBesieger.iGoal = -1;
		aiCount[iSea]++;
		if(kBesieger.iPlace >= 0 && kBesieger.bCanLeave)
			kRoom.aiIfLeft[kBesieger.iPlace]++;
		vAll.push_back(kBesieger);
	}

	// Can they take it now? If not as they stand, then perhaps if the weaker ones beside it make room for the stronger
	const int iLeft = GetHitPointsLeft(kCity);
	for(size_t i = 0; i < vAll.size(); i++)
	{
		vAll[i].iRate = vAll[i].iBlow;
	}
	std::sort(vAll.begin(), vAll.end());
	Siege kSiege;
	Besiegers vCareful;
	for(int iReplace = 0; iReplace <= (bBegin ? 1 : 0); iReplace++)
	{
		Besiegers vNow;
		Besiegers vNowCareful;
		for(size_t i = 0; i < vAll.size(); i++)
		{
			Besieger kBesieger = vAll[i];
			kBesieger.iCan = (iReplace == 1) ? kBesieger.iNowIfRoom : kBesieger.iNow;
			if(kBesieger.iCan != 0)
				vNow.push_back(kBesieger);
			if(kBesieger.iCan != 0 && kBesieger.bCareful)
				vNowCareful.push_back(kBesieger);
		}
		vNowCareful = Choose(vNowCareful, kRoom, iReplace == 1);
		if(SumBlows(vNowCareful) * 100 > SumBlows(vCareful) * ((HasLeader(vNowCareful) && !HasLeader(vCareful)) ? 100 : Rules().iAssaultSurplus))
			vCareful = vNowCareful;
		vNow = Choose(vNow, kRoom, iReplace == 1);
		if(SumBlows(vNow) * 100 < iLeft * Rules().iAssaultSurplus)
			continue;
		// No more of them than it takes
		while(vNow.size() > 1 && (SumBlows(vNow) - vNow.back().iBlow) * 100 >= iLeft * Rules().iAssaultSurplus)
		{
			vNow.pop_back();
		}
		// The owner may not want the city yet. Then nobody strikes in this turn, and they get ready as below
		if(!vNow.empty() && !MayStormNow(kArmy, kCity, vNow.front().iUnitID))
			break;
		kSiege.eAssault = ASSAULT_ALL;
		GivePlaces(kSiege, kPlace, vAll, vNow, kRoom);
		return kSiege;
	}

	// Can they take it within three turns, if those strike who survive it? There may also be no room for more. While siege weapons get ready
	// or wear the city down soon enough, the others save their strength. They have shot already when the others strike
	Besiegers vSoon;
	for(size_t i = 0; i < vAll.size(); i++)
	{
		vAll[i].iCan = vAll[i].iLater;
		if(vAll[i].bCareful && vAll[i].iBlow > 0)
			vSoon.push_back(vAll[i]);
	}
	const int iNow = SumBlows(vCareful);
	const int iHeal = GetHealing(kCity, 0);
	const int iTooStrong = iLeft - (3 * iNow + 2 * iShots - iHeal - GetHealing(kCity, 1));
	const bool bWait = bWeaponsSoon || iTooStrong <= MAX_WAIT_FOR_WEAPONS * (iShots - iHeal);
	if(iNow > 0 && iNow + iShots > iHeal && (iTooStrong <= 0 || (!bWait && iNow * 100 >= SumBlows(Choose(vSoon, kRoom, true)) * (iShots > 0 ? ENOUGH_WITH_WEAPONS : 90)))
	        && MayStormNow(kArmy, kCity, vCareful.front().iUnitID))
	{
		kSiege.eAssault = ASSAULT_CAREFUL;
		GivePlaces(kSiege, kPlace, vAll, vCareful, kRoom);
		return kSiege;
	}

	// Otherwise they get ready for that. The leader waits behind them, and the healthy relieve the wounded
	Besiegers vReady;
	for(size_t i = 0; i < vAll.size(); i++)
	{
		vAll[i].iRate = vAll[i].iDamage * vAll[i].iHealth * ((vAll[i].iPlace >= 0) ? 3 : 2);
		if(!vAll[i].bLeader)
			vReady.push_back(vAll[i]);
	}
	std::sort(vAll.begin(), vAll.end());
	vReady = Choose(vReady, kRoom, true);
	GivePlaces(kSiege, kPlace, vAll, vReady, kRoom);
	for(int iSea = 0; iSea <= 1; iSea++)
	{
		int iReady = 0;
		for(size_t i = 0; i < vReady.size(); i++)
		{
			iReady += ((aiPlaces[iSea] & (1 << vReady[i].iGoal)) != 0) ? 1 : 0;
		}
		kSiege.bBlocked = kSiege.bBlocked || (aiBlocked[iSea] > 0 && aiCount[iSea] > iReady);
	}
	return kSiege;
}

//	--------------------------------------------------------------------------------
/// Where the wounded of a campaign wait: beside the leader (a king heals them there), but not while he is at the front himself
static const CvPlot* GetRestPlot(const CvFieldArmy& kArmy, const CvUnit& kUnit, const CvPlot& kCity)
{
	const CvUnit* pLeader = FindUnit(LeaderOf(kArmy));
	if(pLeader != NULL && IsShip(*pLeader) == IsShip(kUnit) && !pLeader->isEmbarked() && DistanceTo(*pLeader, kCity) >= Rules().iMeetingDistance - 1)
		return pLeader->plot();
	return GetMeetingPlot(kArmy, kUnit);
}

//	--------------------------------------------------------------------------------
/// Is another plot as good for a unit as its own? It is if this brings the unit closer to where it wants to go, or if it is there already
bool WouldGo(const CvUnit& kUnit, const CvPlot& kPlot)
{
	const CvFieldArmy* pArmy = Owner().FindArmyOf(kUnit);
	if(pArmy == NULL || LeaderOf(*pArmy) == kUnit.GetID())
		return false;
	const CvFieldArmy& kArmy = *pArmy;
	const CvCity* pCity = kArmy.HasUnit(kUnit.GetID()) ? GetTarget(kArmy) : NULL;
	const CvPlot* pGoal = NULL;
	int iThere = 3;													// it does not matter where exactly
	if(pCity == NULL)
	{
		int iDistance = 0;
		pGoal = Owner().GetHome(kArmy, kUnit, &iDistance);
		if(iDistance <= 1 && kUnit.getDamage() > 0)
			iThere = 1;												// it heals there
	}
	else
	{
		const CvPlot& kCity = *pCity->plot();
		const bool bAttack = kArmy.ePhase == CvFieldArmy::PHASE_ATTACK;
		const bool bSiege = bAttack && kArmy.eStrategy == CvFieldArmy::STRATEGY_INVADE;
		const bool bWeapon = IsSiegeWeapon(kUnit);
		// A siege weapon that has a place does not give it up, and nobody pushes it closer to the city
		if(bWeapon && ((bSiege && IsFiringPlace(kUnit, *kUnit.plot(), kCity)) || GetDistance(kPlot, kCity) < min(kUnit.GetRange(), DistanceTo(kUnit, kCity))))
			return false;
		if(IsResting(kArmy, kUnit, kCity) || (bSiege && !bWeapon && HealthOf(kUnit) < Rules().iReturnPercent && DistanceTo(kUnit, kCity) > 1))
		{
			pGoal = GetRestPlot(kArmy, kUnit, kCity);
			iThere = 2;												// it rests beside the leader, but others have to pass
		}
		else
		{
			pGoal = bAttack ? &kCity : GetMeetingPlot(kArmy, kUnit);
			iThere = bSiege ? 0 : 3;
		}
	}
	if(pGoal == NULL)
		return false;
	if(GetDistance(kPlot, *pGoal) <= iThere && IsAshore(kUnit, kPlot, *pGoal))
		return true;
	const std::vector<int>& viCosts = GetWay(kUnit, *pGoal);
	const int iCost = viCosts[kPlot.GetPlotIndex()];
	const int iCostHere = viCosts[kUnit.plot()->GetPlotIndex()];
	return iCost >= 0 && (iCostHere < 0 || iCost < iCostHere);
}

//	--------------------------------------------------------------------------------
/// The leader follows a way, but only where his troops are, and the less he can take the further he keeps away from his enemies. He avoids
/// places where they could kill him in their next turn, and rests where no city can hit him. In a siege that is all he fears, because
/// he can only storm the city with the others from close by
static bool StepLeader(const CvFieldArmy& kArmy, CvUnit* pLeader, const Reach& kReach, const CvPlot& kGoal, const CvPlot& kCity, int iMinDistance, bool bResting, bool bSiege = false)
{
	const std::vector<int>& viCosts = GetWay(*pLeader, kGoal);
	const CvUnit* pMiddle = FindMiddle(kArmy.viUnits, IsShip(*pLeader));
	const int iRiskCost = bSiege ? 0 : COST_FLAT * (bResting ? 10 : 2);
	return GoOrChangeSafely(pLeader, kReach, [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0)
			return MAX_INT;
		int iRate = iCost + iRiskCost * GetRisk(*pLeader, kPlot) + 100 * max(0, iMinDistance - GetDistance(kPlot, kCity)) + ((bResting && IsUnderFire(kPlot)) ? 500 : 0);
		if(pMiddle != NULL && !HasCompany(kArmy, kPlot))
			iRate += 1000 + 100 * DistanceTo(*pMiddle, kPlot);
		if(!IsAshore(*pLeader, kPlot, kGoal))
			iRate += COST_NOT_ASHORE;
		return iRate;
	});
}

//	--------------------------------------------------------------------------------
/// Shoot at a city from here, and set up for it if that is necessary. False = no shot in this turn
static bool ShootAtCity(CvUnit* pWeapon, const CvCity& kCity)
{
	if(pWeapon->isOutOfAttacks() || GetHitPointsLeft(kCity) <= 1 || !InRange(*pWeapon, *kCity.plot()))
		return false;
	if(pWeapon->canSetUpForRangedAttack(NULL))
		pWeapon->setSetUpForRangedAttack(true);
	if(!Rules().bGoesAnywhere)
		return OrderShot(pWeapon, *kCity.plot());
	if(!pWeapon->canMove() || !pWeapon->canRangeStrikeAt(kCity.getX(), kCity.getY()))
		return false;
	pWeapon->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), kCity.getX(), kCity.getY());
	return true;
}

//	--------------------------------------------------------------------------------
/// A siege weapon with nothing better to do shoots at enemies who are within its range already
bool ShootAtUnits(CvUnit* pWeapon)
{
	if(pWeapon->isOutOfAttacks())
		return false;
	std::vector<CvPlot*> vpPlots;
	AddRing(*pWeapon->plot(), 1, pWeapon->GetRange(), vpPlots);
	for(size_t i = 0; i < vpPlots.size(); i++)
	{
		const CvPlot& kPlot = *vpPlots[i];
		if(!kPlot.isVisible(Team()) || kPlot.isCity() || SeenDefender(*pWeapon, kPlot) == NULL || !InRange(*pWeapon, kPlot))
			continue;
		if(pWeapon->canSetUpForRangedAttack(NULL))
			pWeapon->setSetUpForRangedAttack(true);
		return pWeapon->canMove() && Strike(pWeapon, Reach(*pWeapon), *pWeapon->plot(), pWeapon->GetRange(), false);
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// The way for a siege weapon to a place from where it can shoot at the city, as far away from it as possible
static void MeasureWayToFire(const CvUnit& kWeapon, const CvPlot& kCity, std::vector<int>& viCosts)
{
	for(int iDistance = kWeapon.GetRange(); iDistance > 1; iDistance--)
	{
		std::vector<CvPlot*> vpPlots;
		std::vector<int> viPlaces;
		AddRing(kCity, iDistance, kWeapon.GetRange(), vpPlots);
		for(size_t i = 0; i < vpPlots.size(); i++)
		{
			const CvPlot& kPlot = *vpPlots[i];
			if(Knows(kPlot) && !kPlot.isImpassable() && !kPlot.isMountain() && IsFiringPlace(kWeapon, kPlot, kCity) && !HasEnemyInSight(kPlot) && HasRoom(kPlot, kWeapon) && IsOnWay(kWeapon, kPlot, false))
				viPlaces.push_back(kPlot.GetPlotIndex());
		}
		if(viPlaces.empty())
			continue;
		MeasureWay(viPlaces, kWeapon, MAX_COST_AROUND, viCosts, true, MustCross(kWeapon, kCity));
		if(viCosts[kWeapon.plot()->GetPlotIndex()] >= 0)
			return;
	}
	viCosts = GetWay(kWeapon, kCity);								// too far away, or there is no room
}

//	--------------------------------------------------------------------------------
/// In a siege a siege weapon goes to its range, where it has a clear shot and is not alone, and never beside the city
static bool GoToFire(CvUnit* pWeapon, const CvPlot& kCity)
{
	std::vector<int> viCosts;
	MeasureWayToFire(*pWeapon, kCity, viCosts);
	const Reach kReach(*pWeapon, MustCross(*pWeapon, kCity));
	return GoOrChangeSafely(pWeapon, kReach, [&](const CvPlot& kPlot) -> int
	{
		const int iDistance = GetDistance(kPlot, kCity);
		const int iProtection = GetProtectionCost(*pWeapon, kPlot);
		if(IsFiringPlace(*pWeapon, kPlot, kCity))
			return iProtection + 3 * (pWeapon->GetRange() - iDistance) + ((kReach.HasMovesLeft(kPlot) || pWeapon->atPlot(kPlot)) ? 0 : 2);
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0 && !pWeapon->atPlot(kPlot))
			return MAX_INT;
		return iProtection + 20 + ((iCost < 0) ? 200 : iCost) + (IsUnderFire(kPlot) ? 10 : 0) + ((iDistance <= 1) ? 1000 : 0);
	});
}

//	--------------------------------------------------------------------------------
/// A siege weapon acts after the others, so that it knows where they are. In a siege it shoots at the city, and if it cannot do that, or its
/// enemies could take it, it goes where it can. Everywhere else it stays with the army or by the leader, and shoots at whoever is near
static bool StepWeapon(const CvFieldArmy& kArmy, CvUnit* pWeapon, const CvCity& kTarget, const Siege* pSiege)
{
	const CvPlot& kCity = *kTarget.plot();
	const CvPlot* pMeeting = GetMeetingPlot(kArmy, *pWeapon);
	const bool bDanger = IsInDanger(*pWeapon, *pWeapon->plot());
	if(pMeeting == NULL || IsResting(kArmy, *pWeapon, kCity))
		return !bDanger && ShootAtUnits(pWeapon);
	// While the others gather for the next assault, it goes on as well if it stands well
	const bool bAlone = GetProtectionCost(*pWeapon, *pWeapon->plot()) >= COST_ALONE;
	if(kArmy.eStrategy == CvFieldArmy::STRATEGY_INVADE && !bDanger && !bAlone && DistanceTo(*pWeapon, kCity) > 1 && ShootAtCity(pWeapon, kTarget))
		return true;
	if(pSiege != NULL)
	{
		// On its way it stops to shoot at defenders outside, who keep the others busy
		if(!bDanger && !bAlone && !IsFiringPlace(*pWeapon, *pWeapon->plot(), kCity) && ShootAtUnits(pWeapon))
			return true;
		return (pWeapon->canMove() && GoToFire(pWeapon, kCity)) || (pWeapon->canMove() && (ShootAtCity(pWeapon, kTarget) || ShootAtUnits(pWeapon)));
	}

	// The raiders have no use for it
	const bool bMarch = kArmy.ePhase == CvFieldArmy::PHASE_MARCH;
	const CvUnit* pLeader = FindUnit(LeaderOf(kArmy));
	const CvPlot& kGoal = (!bMarch && pLeader != NULL && !IsShip(*pLeader) && !pLeader->isEmbarked()) ? *pLeader->plot() : *pMeeting;
	const int iMinDistance = min(Rules().iMeetingDistance - 1, max(2, GetDistance(*pMeeting, kCity)));
	const std::vector<int>& viCosts = GetWay(*pWeapon, kGoal);
	const CvUnit* pMiddle = bMarch ? FindMiddle(kArmy.viUnits, false) : NULL;
	const int iMiddleCost = (pMiddle != NULL && !IsUnderFire(*pWeapon->plot())) ? viCosts[pMiddle->plot()->GetPlotIndex()] : 0;
	const Reach kReach(*pWeapon, MustCross(*pWeapon, kCity));
	if(GoOrChangeSafely(pWeapon, kReach, [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0 || (iCost < iMiddleCost && DistanceTo(*pMiddle, kPlot) > MARCH_AHEAD_WEAPON && !pWeapon->atPlot(kPlot)))
			return MAX_INT;
		const bool bThere = GetDistance(kPlot, kGoal) <= (bMarch ? 2 : 1) && IsAshore(*pWeapon, kPlot, kGoal);
		return 100 * max(0, iMinDistance - GetDistance(kPlot, kCity)) + GetProtectionCost(*pWeapon, kPlot) + (bThere ? 0 : 2 + iCost);
	}))
		return true;
	return pWeapon->canMove() && ShootAtUnits(pWeapon);
}

//	--------------------------------------------------------------------------------
/// Those who have no place beside the city stay with a siege weapon that would be alone without them, or go to it, or stand in front of one
/// that could fall otherwise. On the march they only do that if it is alone already. False = there is none
static bool FindWard(const CvFieldArmy& kArmy, const CvUnit& kUnit, bool bSiege, const Reach& kReach, const CvUnit*& pWard)
{
	pWard = NULL;
	const bool bLeader = kUnit.GetID() == LeaderOf(kArmy);
	for(size_t i = 0; !bLeader && i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pWeapon = FindUnit(kArmy.viUnits[i]);
		if(pWeapon == NULL || !IsSiegeWeapon(*pWeapon) || !IsProtector(kUnit, *pWeapon) || (pWard != NULL && DistanceTo(kUnit, *pWeapon->plot()) >= DistanceTo(kUnit, *pWard->plot())))
			continue;
		const CvPlot& kPlot = *pWeapon->plot();
		if(!HasEnemiesNear(kPlot))
			continue;
		if(HasProtection(*pWeapon, kPlot, bSiege ? &kUnit : NULL) && (FindProtector(*pWeapon, kPlot, &kUnit) != NULL || !HasRoom(kPlot, kUnit) || !IsDeadly(*pWeapon, kPlot, pWeapon->GetCurrHitPoints())))
			continue;
		for(size_t iPlot = 0; pWard != pWeapon && iPlot < kReach.GetPlots().size(); iPlot++)
		{
			if(GetDistance(*GC.getMap().plotByIndex(kReach.GetPlots()[iPlot]), kPlot) <= 1)
				pWard = pWeapon;
		}
	}
	return pWard != NULL;
}

//	--------------------------------------------------------------------------------
/// The badly wounded leave the front, the leader as well, and wait behind it for better times. In a siege all of the wounded do who have no
/// place beside the city, because others have to pass them, and somebody may have to make room for a stronger one
static bool StepBack(const CvFieldArmy& kArmy, CvUnit* pUnit, const CvPlot& kCity, const Siege* pSiege)
{
	const CvPlot* pMeeting = GetMeetingPlot(kArmy, *pUnit);
	if(pMeeting == NULL)
		return false;
	const int iMinDistance = Rules().iMeetingDistance - 1;
	const bool bWeapon = IsSiegeWeapon(*pUnit);
	if(bWeapon && !IsResting(kArmy, *pUnit, kCity))
		return pSiege != NULL && DistanceTo(*pUnit, kCity) <= 1 && GoToFire(pUnit, kCity);
	const bool bWounded = pSiege != NULL && pUnit->GetID() != LeaderOf(kArmy) && !pSiege->IsStormer(*pUnit) && HealthOf(*pUnit) < Rules().iReturnPercent;
	if(!bWounded && !IsResting(kArmy, *pUnit, kCity))
	{
		if(pSiege == NULL || !pSiege->IsLeaver(*pUnit) || DistanceTo(*pUnit, kCity) > 1)
			return false;
		const std::vector<int>& viCosts = GetWay(*pUnit, kCity);
		return GoToBest(pUnit, Reach(*pUnit, MustCross(*pUnit, kCity)), [&](const CvPlot& kPlot) -> int
		{
			const int iCost = viCosts[kPlot.GetPlotIndex()];
			return (iCost < 0) ? MAX_INT : iCost + ((GetDistance(kPlot, kCity) <= 1) ? 1000 : 0);
		});
	}
	if(!bWeapon && Plunder(pUnit, kArmy.eEnemy))
		return true;
	const Reach kReach(*pUnit, MustCross(*pUnit, *pMeeting));
	if(pUnit->GetID() == LeaderOf(kArmy))
		return StepLeader(kArmy, pUnit, kReach, *pMeeting, kCity, iMinDistance, true);

	const CvPlot& kGoal = *GetRestPlot(kArmy, *pUnit, kCity);
	const std::vector<int>& viCosts = GetWay(*pUnit, kGoal);
	const auto kRate = [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0)
			return MAX_INT;
		const int iTooClose = 100 * max(0, iMinDistance - GetDistance(kPlot, kCity)) + (IsUnderFire(kPlot) ? 500 : 0);
		return iTooClose + ((GetDistance(kPlot, kGoal) <= 1 && IsAshore(*pUnit, kPlot, kGoal)) ? 0 : iCost);
	};
	return bWeapon ? GoOrChangeSafely(pUnit, kReach, kRate) : GoOrChange(pUnit, kReach, kRate);
}

//	--------------------------------------------------------------------------------
/// Those who shoot go first: at enemies who stand where the others want to attack from, and then at the city. With bFromHere they do not
/// move for it
static bool StepShoot(const CvFieldArmy& kArmy, CvUnit* pUnit, CvCity& kCity, const Siege& kSiege, bool bFromHere = false)
{
	const CvPlot& kPlot = *kCity.plot();
	if(!pUnit->IsCanAttackRanged() || pUnit->isOutOfAttacks() || IsResting(kArmy, *pUnit, kPlot))
		return false;
	// Siege weapons only move after the others (StepWeapon). One in danger waits as well, because the others may help it first
	if(IsSiegeWeapon(*pUnit))
		return (kSiege.eAssault == ASSAULT_ALL || !IsInDanger(*pUnit, *pUnit->plot())) && ShootAtCity(pUnit, kCity);

	// Whoever can also strike a blow takes the city with it as soon as that is possible
	int iTaken = 0;
	const int iLeft = GetHitPointsLeft(kCity);
	const int iBlow = BlowOn(*pUnit, kCity, &iTaken);
	if(iBlow >= iLeft && iTaken < pUnit->GetCurrHitPoints() && MayStormNow(kArmy, kCity, pUnit->GetID()) && StormCity(pUnit, kCity))
		return true;
	if(iBlow > 0 && kSiege.eAssault == ASSAULT_ALL && kSiege.IsStormer(*pUnit))
		return false;

	if(InRange(*pUnit, kPlot) && pUnit->canSetUpForRangedAttack(NULL))
		pUnit->setSetUpForRangedAttack(true);
	const Reach kReach(*pUnit, MustCross(*pUnit, kPlot));
	if(kSiege.bBlocked && Strike(pUnit, kReach, kPlot, 1, false))
		return true;
	if(!Rules().bGoesAnywhere && iLeft > 1 && InRange(*pUnit, kPlot))
		return OrderShot(pUnit, kPlot);
	if(Rules().bGoesAnywhere && iLeft > 1 && pUnit->canRangeStrikeAt(kPlot.getX(), kPlot.getY()))
	{
		pUnit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), kPlot.getX(), kPlot.getY());
		return true;
	}
	if(bFromHere || InRange(*pUnit, kPlot))
		return false;

	// He needs a clear shot, but cannot tell before he sees the city
	const CvPlot* pPlace = kSiege.GetPlace(*pUnit);
	if(pPlace != NULL && DistanceTo(*pUnit, kPlot) > 1 && GoTo(pUnit, *pPlace))
		return true;
	const int iRange = pUnit->GetRange();
	const int iMinDistance = kSiege.IsStormer(*pUnit) ? 1 : max(2, iRange);
	const bool bVisible = kPlot.isVisible(Team());
	const std::vector<int>& viCosts = GetWay(*pUnit, kPlot);
	return GoToBest(pUnit, kReach, [&](const CvPlot& kPlace) -> int
	{
		const int iCost = viCosts[kPlace.GetPlotIndex()];
		const int iDistance = GetDistance(kPlace, kPlot);
		if(iCost < 0)
			return MAX_INT;
		const int iRate = (iDistance < iMinDistance) ? 1000 : 0;
		if(iDistance <= iRange && (!Rules().bGoesAnywhere || !bVisible || pUnit->canEverRangeStrikeAt(kPlot.getX(), kPlot.getY(), &kPlace)))
			return iRate + (kReach.HasMovesLeft(kPlace) ? 0 : 100) - iDistance;
		return iRate + 200 + iCost;
	});
}

//	--------------------------------------------------------------------------------
/// Storm the city according to the plan. Whoever can take it with one blow does so in any case
static bool StepStorm(const CvFieldArmy& kArmy, CvUnit* pUnit, const CvCity& kCity, const Siege& kSiege)
{
	if(pUnit->isOutOfAttacks() || IsResting(kArmy, *pUnit, *kCity.plot()))
		return false;
	int iTaken = 0;
	const bool bLeader = pUnit->GetID() == LeaderOf(kArmy);
	const int iBlow = BlowOn(*pUnit, kCity, &iTaken);
	const int iHealth = (pUnit->GetCurrHitPoints() - iTaken) * 100 / max(1, pUnit->GetMaxHitPoints());
	const bool bTakes = iBlow >= GetHitPointsLeft(kCity) && iHealth > 0;
	// If it should have fallen and still stands after those who were meant to take it, the others try their luck as well
	if(iBlow <= 0 || (!bTakes && (kSiege.eAssault == ASSAULT_WAIT || (kSiege.eAssault == ASSAULT_CAREFUL && !kSiege.IsStormer(*pUnit)))))
		return false;
	// Also the one who could take it alone asks first, whatever the plan says
	if(!MayStormNow(kArmy, kCity, pUnit->GetID()))
		return false;
	int iMinHealth = bLeader ? Rules().iLeaderRetreatPercent : MIN_HEALTH;
	if(bTakes || kSiege.eAssault == ASSAULT_ALL)
		iMinHealth = bLeader ? MIN_LEADER_HEALTH : -1000;
	if(iHealth < iMinHealth)
		return false;
	// He strikes from his own place, so that the others find theirs free
	const CvPlot* pPlace = kSiege.GetPlace(*pUnit);
	if(bLeader && !bTakes && (pPlace == NULL || IsDeadly(*pUnit, *pPlace, pUnit->GetCurrHitPoints() - iTaken)))
		return false;
	if(pPlace != NULL && DistanceTo(*pUnit, *kCity.plot()) > 1 && Reach(*pUnit).HasMovesLeft(*pPlace) && GoTo(pUnit, *pPlace))
		return true;
	return StormCity(pUnit, kCity);
}

//	--------------------------------------------------------------------------------
/// Take one of the free places beside a city, or go around the others in order to get to one
static bool StepBeside(CvUnit* pUnit, const Reach& kReach, const CvPlot& kCity)
{
	std::vector<int> viPlaces;
	for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
	{
		const CvPlot* pPlot = plotDirection(kCity.getX(), kCity.getY(), (DirectionTypes)iDirection);
		if(pPlot != NULL && Knows(*pPlot) && (Rules().bGoesAnywhere || (!KnownCity(*pPlot) && IsOnWay(*pUnit, *pPlot, false)))
		    && pPlot->isWater() == IsShip(*pUnit) && !HasEnemyInSight(*pPlot) && HasRoom(*pPlot, *pUnit))
			viPlaces.push_back(pPlot->GetPlotIndex());
	}
	std::vector<int> viCosts;
	MeasureWay(viPlaces, *pUnit, MAX_COST_AROUND, viCosts, true, MustCross(*pUnit, kCity));
	return GoToBest(pUnit, kReach, [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		return (iCost >= 0) ? iCost : MAX_INT;
	});
}

//	--------------------------------------------------------------------------------
/// Where those go who can still fight: to the meeting place, or in a siege as close to the city as there is room, so that they can attack in
/// the next turn
static bool StepOn(const CvFieldArmy& kArmy, CvUnit* pUnit, const Reach& kReach, const CvCity& kTarget, const CvPlot& kMeeting, const Siege* pSiege)
{
	const bool bAttack = kArmy.ePhase == CvFieldArmy::PHASE_ATTACK;
	const CvPlot& kCity = *kTarget.plot();
	const CvPlot& kGoal = (pSiege != NULL) ? kCity : kMeeting;
	// An army that begins close to the city also meets there
	int iMinDistance = min(Rules().iMeetingDistance - 1, max(2, GetDistance(kMeeting, kCity)));
	if(pUnit->GetID() == LeaderOf(kArmy))
	{
		if(pSiege != NULL)
			iMinDistance = min(iMinDistance, max(2, pUnit->baseMoves()));
		return StepLeader(kArmy, pUnit, kReach, bAttack ? kCity : kMeeting, kCity, iMinDistance, false, pSiege != NULL);
	}
	// The siege comes before the loot: a blow is worth little without all the others
	if(pSiege != NULL && pSiege->IsStormer(*pUnit))
	{
		if(DistanceTo(*pUnit, kCity) <= 1)
			return false;
		if(StepBeside(pUnit, kReach, kCity))
			return true;
	}
	if(bAttack && (Plunder(pUnit, kArmy.eEnemy) || GoToLoot(pUnit, kReach, kTarget, pSiege != NULL)))
		return true;
	if(pSiege != NULL)
		iMinDistance = max(2, pUnit->IsCanAttackRanged() ? pUnit->GetRange() : 0);

	// On the march the fast ones wait for the rest
	const std::vector<int>& viCosts = GetWay(*pUnit, kGoal);
	int iCount = 0;
	const CvUnit* pMiddle = bAttack ? NULL : FindMiddle(kArmy.viUnits, IsShip(*pUnit), &iCount);
	const int iMiddleCost = (pMiddle != NULL && !IsUnderFire(*pUnit->plot())) ? viCosts[pMiddle->plot()->GetPlotIndex()] : 0;
	// While they wait for the others at the meeting place, the wounded gather around the leader (a king heals them), and the rest leave these
	// places to them
	const CvUnit* pLeader = FindUnit(LeaderOf(kArmy));
	const bool bLeader = pSiege == NULL && pLeader != NULL && IsShip(*pLeader) == IsShip(*pUnit) && DistanceTo(*pLeader, kGoal) <= 3;
	const bool bHurt = pUnit->getDamage() > 0;
	return GoOrChange(pUnit, kReach, [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0 || (iCost < iMiddleCost && DistanceTo(*pMiddle, kPlot) > MARCH_AHEAD + iCount / 4 && !pUnit->atPlot(kPlot)))
			return MAX_INT;
		const int iTooClose = 100 * max(0, iMinDistance - GetDistance(kPlot, kCity));
		const bool bByLeader = bLeader && GetDistance(kPlot, *pLeader->plot()) <= 1;
		if(pSiege != NULL || (GetDistance(kPlot, kGoal) > 2 && !bByLeader) || !IsAshore(*pUnit, kPlot, kGoal))
			return iTooClose + 2 + iCost;
		return iTooClose + ((bLeader && bByLeader != bHurt) ? 1 : 0);
	});
}

//	--------------------------------------------------------------------------------
/// Everyone who still can moves up, plunders, or strikes at enemies on the way
static bool StepFollow(const CvFieldArmy& kArmy, CvUnit* pUnit, const CvCity* pCity, const Siege* pSiege)
{
	if(IsSiegeWeapon(*pUnit))
		return pCity != NULL && StepWeapon(kArmy, pUnit, *pCity, pSiege);
	const bool bAttack = kArmy.ePhase == CvFieldArmy::PHASE_ATTACK;
	const CvPlot* pMeeting = GetMeetingPlot(kArmy, *pUnit);
	if(pSiege != NULL && pCity != NULL && StepStorm(kArmy, pUnit, *pCity, *pSiege))
		return true;
	// Whoever has a place beside the city takes it first (StepOn)
	const bool bToPlace = pSiege != NULL && pCity != NULL && pSiege->IsStormer(*pUnit) && DistanceTo(*pUnit, *pCity->plot()) > 1;
	if(bAttack && !bToPlace && Plunder(pUnit, kArmy.eEnemy))
		return true;
	// On the march they only strike at what is close to their way, and rather go on than fight with somebody whom they cannot kill
	const Reach kReach(*pUnit, pCity != NULL && MustCross(*pUnit, *pCity->plot()));
	const int iReach = max(pUnit->GetRange(), pUnit->baseMoves());
	const int iRange = bAttack ? iReach : min(iReach, 2);
	const bool bStay = pCity == NULL || pMeeting == NULL || IsResting(kArmy, *pUnit, *pCity->plot());
	const bool bGoOn = !bAttack && !bStay && !IsAtMeeting(kArmy, *pUnit);
	if(Strike(pUnit, kReach, *pUnit->plot(), iRange, true, bGoOn))
		return true;
	if(bStay)
		return false;
	const CvUnit* pWard = NULL;
	if((pSiege == NULL || !pSiege->IsStormer(*pUnit)) && FindWard(kArmy, *pUnit, pSiege != NULL, kReach, pWard))
	{
		const CvPlot& kWard = *pWard->plot();
		return GoToBest(pUnit, kReach, [&](const CvPlot& kPlot) -> int { return (GetDistance(kPlot, kWard) <= 1) ? GetDistance(kPlot, kWard) : MAX_INT; });
	}
	return StepOn(kArmy, pUnit, kReach, *pCity, *pMeeting, pSiege) || (bGoOn && pUnit->canMove() && !pUnit->isInCombat() && Strike(pUnit, kReach, *pUnit->plot(), iRange, true));
}

//	--------------------------------------------------------------------------------
//	THE TURN OF AN ARMY
//	--------------------------------------------------------------------------------

/// Forget what the armies found out and how far they came (new game, load)
void Reset(CvArmyTurn& kTurn)
{
	kTurn = CvArmyTurn();
}

//	--------------------------------------------------------------------------------
/// Throw away what an army found out; how far the armies came stays. It is good for that army's turn only, and it is large: for every way a
/// list of numbers as long as the map. The memory itself goes back, not only the size, because the 32-bit game has little of it
void ForgetWays(CvArmyTurn& kTurn)
{
	std::vector<bool>().swap(kTurn.vbUnderFire);
	std::map<std::pair<int, std::vector<int> >, std::vector<int> >().swap(kTurn.mWays);
}

//	--------------------------------------------------------------------------------
/// Who acts in this stage, and in which order
static void BeginStage(CvFieldArmy& kArmy, int iStage)
{
	CvArmyTurn& kTurn = Turn();
	kTurn.iStage = iStage;
	kTurn.viUnits.clear();
	kTurn.iUnit = 0;
	kTurn.iStep = 0;
	kTurn.bSiege = false;
	// The city has just fallen, or is somebody else's. The owner says where those who can still move go on to
	if(iStage == STAGE_FOLLOW && kArmy.eStrategy == CvFieldArmy::STRATEGY_INVADE && GetTarget(kArmy) == NULL)
		Owner().OnTargetGone(kArmy);

	CvCity* pCity = GetTarget(kArmy);
	if(iStage < STAGE_HOME && pCity != NULL && kArmy.ePhase == CvFieldArmy::PHASE_ATTACK && kArmy.eStrategy == CvFieldArmy::STRATEGY_INVADE)
	{
		if(IsLanding(kArmy) && IsOverseas(kArmy, *pCity))
			return;
		kTurn.bSiege = true;
		kTurn.kSiege = PlanSiege(kArmy, *pCity, iStage == STAGE_BACK);
	}
	if((iStage == STAGE_RUSH || iStage == STAGE_SHOOT || iStage == STAGE_STORM) && !kTurn.bSiege)
		return;
	if(iStage == STAGE_RUSH && kTurn.kSiege.eAssault != ASSAULT_ALL)
		return;

	std::vector<std::pair<int, int> > vOrder;
	std::vector<int> viMembers;
	Owner().GetMembers(kArmy, viMembers);
	const int iLeader = LeaderOf(kArmy);
	for(size_t i = 0; i < viMembers.size(); i++)
	{
		const CvUnit& kUnit = *FindUnit(viMembers[i]);
		const bool bLeader = kUnit.GetID() == iLeader;
		const bool bCampaign = kArmy.IsActive() && (bLeader || kArmy.HasUnit(kUnit.GetID()));
		if(bCampaign != (iStage < STAGE_HOME))
			continue;
		const bool bStormer = kTurn.bSiege && kTurn.kSiege.IsStormer(kUnit);
		int iOrder = 0;
		switch(iStage)
		{
		case STAGE_BACK:
			// The leader first, because the others gather around him
			iOrder = bLeader ? -1 : HealthOf(kUnit);
			break;
		case STAGE_RUSH:
		case STAGE_STORM:
			// The leader comes last, unless he is the only one who is needed
			iOrder = (bLeader ? 2 : 1) * 10000 - BlowOn(kUnit, *pCity);
			if(!bStormer)
				iOrder = (iStage == STAGE_RUSH) ? MIN_INT : iOrder + 50000;
			break;
		case STAGE_HOME:
			// The healthy make room for the wounded, and siege weapons come after those who can hold the city
			iOrder = bLeader ? MAX_INT : (IsSiegeWeapon(kUnit) ? 10000 : 0) + kUnit.getDamage();
			break;
		default:
			iOrder = bLeader ? MAX_INT : ((pCity != NULL) ? DistanceTo(kUnit, *pCity->plot()) : 0) + (IsSiegeWeapon(kUnit) ? 10000 : 0);
			break;
		}
		vOrder.push_back(std::make_pair(iOrder, kUnit.GetID()));
	}
	std::sort(vOrder.begin(), vOrder.end());
	for(size_t i = 0; i < vOrder.size(); i++)
	{
		kTurn.viUnits.push_back(vOrder[i].second);
	}
}

//	--------------------------------------------------------------------------------
/// A visible enemy ship beside an embarkation place is a reason to prefer a different one
static bool EnemyShipBeside(const CvPlot& kPlot)
{
	for(int i = 0; i < NUM_DIRECTION_TYPES; i++)
	{
		const CvPlot* pNext = plotDirection(kPlot.getX(), kPlot.getY(), (DirectionTypes)i);
		if(pNext == NULL || !SeesPlot(*pNext))
			continue;
		for(int j = 0; j < pNext->getNumUnits(); j++)
		{
			const CvUnit* pEnemy = pNext->getUnitByIndex(j);
			if(IsDangerous(pEnemy) && IsShip(*pEnemy))
				return true;
		}
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// A free escort meets the nearest man still waiting to embark. Once it protects someone, it advances with him
static const CvPlot* PickUp(const CvFieldArmy& kArmy, const CvUnit& kShip, const CvPlot& kLand)
{
	const CvUnit* pBest = NULL;
	int iBest = MAX_INT;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(kArmy.viUnits[i]);
		if(pUnit == NULL || IsShip(*pUnit) || pUnit->plot()->getArea() == kLand.getArea())
			continue;
		const int iDistance = DistanceTo(kShip, *pUnit->plot());
		if(pUnit->isEmbarked())
		{
			if(iDistance <= 1)
				return NULL;
			if(HasEscort(kArmy, *pUnit->plot()))
				continue;
		}
		const int iRate = iDistance - (pUnit->isEmbarked() ? Rules().iMaxRange : 0);
		if(iRate < iBest)
		{
			iBest = iRate;
			pBest = pUnit;
		}
	}
	return pBest == NULL ? NULL : pBest->plot();
}

//	--------------------------------------------------------------------------------
/// Can a transport go here and still leave its escort a step forward? Only four hexes touch both ends of a step,
/// including the ends. Leave one free for a change of direction and collect the next group on a later pass
static int EscortCost(const CvFieldArmy& kArmy, const CvPlot& kPlot, const CvPlot& kSea, bool bBoarding)
{
	const int iMaxGuarded = 3;
	int iBest = MAX_INT;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pShip = FindUnit(kArmy.viUnits[i]);
		if(pShip == NULL || !CanEscort(*pShip) || DistanceTo(*pShip, kPlot) > 1 || Owner().FindArmyOf(*pShip) != &kArmy)
			continue;
		if(bBoarding)
		{
			int iGuarded = 0;
			for(size_t j = 0; j < kArmy.viUnits.size(); j++)
			{
				const CvUnit* pTroop = FindUnit(kArmy.viUnits[j]);
				if(pTroop != NULL && pTroop->isEmbarked() && DistanceTo(*pShip, *pTroop->plot()) <= 1)
					iGuarded++;
			}
			if(iGuarded >= iMaxGuarded)
				continue;
		}
		if(pShip->atPlot(kSea))
			return 0;
		const std::vector<int>& viSea = GetWay(*pShip, kSea);
		const int iAhead = viSea[pShip->plot()->GetPlotIndex()];
		if(iAhead < 0)
			continue;
		iBest = 1;
		for(int j = 0; j < NUM_DIRECTION_TYPES; j++)
		{
			const CvPlot* pNext = plotDirection(pShip->getX(), pShip->getY(), (DirectionTypes)j);
			if(pNext == NULL || viSea[pNext->GetPlotIndex()] < 0 || viSea[pNext->GetPlotIndex()] >= iAhead || !pNext->isWater())
				continue;
			if(GetDistance(kPlot, *pNext) <= 1)
				return 0;
			break;
		}
	}
	return iBest;
}

//	--------------------------------------------------------------------------------
/// During the passage everyone, siege weapons included, moves under the same escort rule. They make room on the
/// beach by moving inland. There are no swaps, independent retreats or attacks on the city before they gather
static bool StepLanding(const CvFieldArmy& kArmy, CvUnit* pUnit, const CvPlot& kCity)
{
	const CvPlot* pLand = GC.getMap().plotByIndex(kArmy.iLandMeeting);
	const CvPlot* pSea = GC.getMap().plotByIndex(kArmy.iSeaMeeting);
	const bool bShip = IsShip(*pUnit);
	const bool bLanded = !bShip && pUnit->plot()->getArea() == kCity.getArea();
	if(pLand == NULL || !Knows(*pLand) || pLand->isWater() || pLand->getArea() != kCity.getArea())
		return false;
	// After the last soldier lands the ships can go home while the soldiers finish gathering
	if(!bLanded && (pSea == NULL || !Knows(*pSea) || !pSea->isShallowWater() || GetDistance(*pLand, *pSea) != 1))
		return false;
	if((bShip && !CanEscort(*pUnit)) || (!bShip && !bLanded && !pUnit->CanEverEmbark()))
		return false;
	const CvPlot* pPickUp = bShip ? PickUp(kArmy, *pUnit, *pLand) : NULL;
	const std::vector<int>& viCosts = GetWay(*pUnit, bShip ? *pSea : *pLand);
	const CvPlot& kHere = *pUnit->plot();
	const auto kRate = [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		if(iCost < 0 || (bShip && (!kPlot.isShallowWater() || kPlot.getArea() != pSea->getArea())))
			return MAX_INT;
		if(bShip)
			return pPickUp != NULL ? GetDistance(kPlot, *pPickUp) * 100 + iCost : iCost;
		if(!kPlot.isWater() && kPlot.getArea() == kCity.getArea())
		{
			// Leave the first strip free for whoever follows
			if(!bLanded && InlandWay(*pUnit, kCity)[kPlot.GetPlotIndex()] < 0)
				return MAX_INT;
			const int iDistance = GetDistance(kPlot, *pLand);
			const int iLine = max(3, GetDistance(*pLand, kCity) - 1);
			return iDistance > 3 ? iCost : -200 + 30 * max(0, 2 - iDistance) + 10 * abs(GetDistance(kPlot, kCity) - iLine) + iDistance;
		}
		if(bLanded || (pUnit->isEmbarked() && !kPlot.isWater()))
			return MAX_INT;
		if(!kPlot.isWater())
			return 10 * iCost;
		if(!kPlot.isShallowWater() || kPlot.getArea() != pSea->getArea())
			return MAX_INT;
		const int iCover = EscortCost(kArmy, kPlot, *pSea, !pUnit->isEmbarked());
		return iCover == MAX_INT ? MAX_INT : 10 * iCost + 10 * iCover + (EnemyShipBeside(kPlot) ? 5 : 0);
	};
	const CvPlot* pBest = NULL;
	int iBest = kRate(kHere);
	// In a full column allow one sideways step per pass to free a neighbour's way
	const bool bSideways = Turn().iStep == 1 && kHere.isWater() && kHere.GetPlotIndex() != kArmy.iSeaMeeting;
	for(int iDir = 0; iDir < NUM_DIRECTION_TYPES; iDir++)
	{
		const CvPlot* pNext = plotDirection(kHere.getX(), kHere.getY(), (DirectionTypes)iDir);
		if(pNext == NULL || !SeesPlot(*pNext) || !IsOnWay(*pUnit, *pNext, true) || ForeignCity(*pNext) || HasEnemyInSight(*pNext) || pNext->isMountain() || !HasRoom(*pNext, *pUnit))
			continue;
		const int iRate = kRate(*pNext);
		if(iRate >= iBest && !(bSideways && pBest == NULL && iRate == iBest && iRate < MAX_INT))
			continue;
		if(!KeepsCover(kArmy, *pUnit, *pNext))
			continue;
		pBest = pNext;
		iBest = iRate;
	}
	if(pBest != NULL)
		return GoTo(pUnit, *pBest);
	return bShip && pUnit->IsCanAttackRanged() && ShootAtUnits(pUnit);
}

//	--------------------------------------------------------------------------------
/// The next order for a unit in this stage. False = there is none
static bool DoStep(const CvFieldArmy& kArmy, CvUnit* pUnit)
{
	const CvArmyTurn& kTurn = Turn();
	CvCity* pCity = GetTarget(kArmy);
	const Siege* pSiege = (kTurn.bSiege && pCity != NULL) ? &kTurn.kSiege : NULL;
	if(IsLanding(kArmy))
	{
		if(pCity == NULL)
			return false;
		if(kArmy.ePhase == CvFieldArmy::PHASE_MARCH)
			return (kTurn.iStage == STAGE_BACK || kTurn.iStage == STAGE_FOLLOW) && StepLanding(kArmy, pUnit, *pCity->plot());
		if(pUnit->isEmbarked() || (IsShip(*pUnit) && GetWay(*pUnit, *pCity->plot())[pUnit->plot()->GetPlotIndex()] < 0))
			return false;
	}
	switch(kTurn.iStage)
	{
	case STAGE_BACK:
		return pCity != NULL && StepBack(kArmy, pUnit, *pCity->plot(), pSiege);
	case STAGE_RUSH:
		if(pSiege == NULL)
			return false;
		return pSiege->IsStormer(*pUnit) ? StepStorm(kArmy, pUnit, *pCity, *pSiege) : StepShoot(kArmy, pUnit, *pCity, *pSiege, true);
	case STAGE_SHOOT:
		return pCity != NULL && StepShoot(kArmy, pUnit, *pCity, kTurn.kSiege);
	case STAGE_STORM:
		return pCity != NULL && StepStorm(kArmy, pUnit, *pCity, kTurn.kSiege);
	case STAGE_FOLLOW:
		return kArmy.IsActive() && StepFollow(kArmy, pUnit, pCity, pSiege);
	case STAGE_HOME:
		return Owner().DoHomeStep(kArmy, pUnit);
	default:
		return false;
	}
}

//	--------------------------------------------------------------------------------
/// All orders for the next unit. False = a fight is on screen
static bool DoOrders(int iArmyID)
{
	CvArmyTurn& kTurn = Turn();
	const int iUnitID = kTurn.viUnits[kTurn.iUnit];
	while(true)
	{
		CvFieldArmy* pArmy = Owner().FindArmy(iArmyID, false);
		if(pArmy == NULL)
			return true;
		Owner().BeforeOrders(iArmyID);
		pArmy = Owner().FindArmy(iArmyID, false);
		if(pArmy == NULL)
			return true;
		CvUnit* pUnit = FindUnit(iUnitID);
		if(!Rules().bGoesAnywhere && pUnit != NULL && kTurn.iStep > 0 && StillOurs(*pArmy, *pUnit) && pUnit->IsBusy())
			return false;
		if(pUnit == NULL || pUnit->TurnProcessed() || !pUnit->canMove() || kTurn.iStep >= 8)
			return true;
		// A unit may have left since the stage began, even during its last order. Only the leader campaigns outside the list.
		if(kTurn.iStage != STAGE_HOME && !pArmy->HasUnit(iUnitID) && iUnitID != LeaderOf(*pArmy))
			return true;
		if(!Rules().bGoesAnywhere && (kTurn.sStopped.count(iUnitID) || !ReadyForOrder(*pArmy, *pUnit)))
			return true;
		const int iMoves = Rules().bGoesAnywhere ? 0 : pUnit->movesLeft();
		kTurn.iStep++;
		if(!DoStep(*pArmy, pUnit))
			return true;
		if(Rules().bGoesAnywhere)
		{
			pUnit = GET_PLAYER(Player()).getUnit(iUnitID);
			if(pUnit != NULL && pUnit->isInCombat())
				return false;
			continue;
		}
		pUnit = FindUnit(iUnitID);
		pArmy = Owner().FindArmy(iArmyID, false);
		if(pUnit == NULL || pArmy == NULL || !StillOurs(*pArmy, *pUnit))
			return true;
		if(pUnit->isInCombat() || pUnit->IsBusy())
			return false;
		if(pUnit->movesLeft() >= iMoves || pUnit->GetLengthMissionQueue() != 0)
		{
			kTurn.sStopped.insert(iUnitID);
			return true;
		}
	}
}

//	--------------------------------------------------------------------------------
/// All armies of this owner make their plans and act. False = a fight is on screen, and this has to be called again in the next update of the
/// same turn. It opens its own Scope
bool DoTurn(CvArmyOwner& kOwner)
{
	const Scope kScope(kOwner);
	CvArmyTurn& kTurn = Turn();
	if(kTurn.iTurn != GC.getGame().getGameTurn())
	{
		// Only how far they came is forgotten here. What they found out stays until an army begins its plans
		kTurn.iTurn = GC.getGame().getGameTurn();
		kTurn.viArmies.clear();
		kTurn.sStopped.clear();
		Owner().GetArmies(kTurn.viArmies);
		kTurn.iArmy = 0;
		kTurn.iStage = STAGE_PLANS;
		kTurn.viUnits.clear();
		kTurn.iUnit = 0;
		kTurn.iStep = 0;
		kTurn.bSiege = false;
		kTurn.kSiege = Siege();
	}
	for(; kTurn.iArmy < kTurn.viArmies.size(); kTurn.iArmy++, kTurn.iStage = STAGE_PLANS)
	{
		const int iArmyID = kTurn.viArmies[kTurn.iArmy];
		while(CvFieldArmy* pArmy = Owner().FindArmy(iArmyID, true))
		{
			if(kTurn.iStage == STAGE_PLANS)
			{
				ForgetWays(kTurn);
				kTurn.iStormAnswer = -1;
				Owner().BeforeOrders(iArmyID);
				pArmy = Owner().FindArmy(iArmyID, true);
				if(pArmy == NULL)
					break;
				Owner().MakePlans(iArmyID);
			}
			for(; kTurn.iStage > STAGE_PLANS && kTurn.iUnit < kTurn.viUnits.size(); kTurn.iUnit++, kTurn.iStep = 0)
			{
				if(!DoOrders(iArmyID))
					return false;
			}
			pArmy = Owner().FindArmy(iArmyID, true);
			if(pArmy == NULL || kTurn.iStage + 1 >= NUM_STAGES)
				break;
			BeginStage(*pArmy, kTurn.iStage + 1);
		}
	}
	Owner().EndTurn();
	// Nobody asks for a way from here until the next army begins its plans, and that army measures its own
	ForgetWays(kTurn);
	return true;
}
}
