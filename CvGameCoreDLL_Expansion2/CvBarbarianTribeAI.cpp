/*	-------------------------------------------------------------------------------------------------------
	The orders of the barbarian kings
	------------------------------------------------------------------------------------------------------- */
#include "CvGameCoreDLLPCH.h"
#include "CvBarbarianTribeAI.h"
#include "CvBarbarianTribes.h"
#include "CvFieldArmy.h"
#include "CvGameCoreUtils.h"
#include "CvNotifications.h"
#include "CvSiegeLog.h"
#include "CvTypes.h"
#include "CvUnitMovement.h"
#include <map>
#include <set>

using namespace FieldArmy;

typedef CvBarbarianTribes::Tribe Tribe;
typedef CvBarbarianTribes::Campaign Campaign;

//	--------------------------------------------------------------------------------
/// What the army code asks its owner, as a king answers for his tribe. Every answer is what that code did when it knew only tribes
class CvTribeArmyOwner : public CvArmyOwner
{
public:
	virtual PlayerTypes GetPlayer() const { return BARBARIAN_PLAYER; }
	virtual TeamTypes GetTeam() const { return BARBARIAN_TEAM; }		// by its name, whatever team a script may put the barbarians in
	virtual const CvArmyRules& GetRules();
	virtual CvArmyTurn& GetTurn() { return m_kTurn; }
	virtual void GetArmies(std::vector<int>& viArmies) const;
	virtual CvFieldArmy* FindArmy(int iArmyID, bool bMustLead);
	virtual const CvFieldArmy* FindArmyOf(const CvUnit& kUnit) const;
	virtual int GetLeader(const CvFieldArmy& kArmy) const;
	virtual void GetMembers(const CvFieldArmy& kArmy, std::vector<int>& viMembers) const;
	virtual bool IsComrade(const CvUnit& kUnit, const CvUnit& kOther) const;
	virtual bool IsSeaArmy(const CvFieldArmy& kArmy) const;
	virtual const CvPlot* GetHome(const CvFieldArmy& kArmy, const CvUnit& kUnit, int* piDistance) const;
	// The barbarians know the whole map and everybody on it. With bSeesAll and bGoesAnywhere three of the four are not even asked
	virtual bool SeesUnit(const CvUnit&) const { return true; }
	virtual bool KnowsCity(const CvCity&) const { return true; }
	virtual bool KnowsPlot(const CvPlot&) const { return true; }
	virtual bool CanPass(const CvUnit&, const CvPlot&) const { return true; }
	virtual int GetKnownDamage(const CvCity& kCity) const { return kCity.getDamage(); }
	virtual int GetHiddenDefense(const CvCity&, int) const { return 0; }
	virtual void BeforeOrders(int iArmyID);
	virtual void MakePlans(int iArmyID);
	virtual void OnTargetGone(CvFieldArmy& kArmy);
	virtual bool DoHomeStep(const CvFieldArmy& kArmy, CvUnit* pUnit);
	virtual void EndTurn();

private:
	CvArmyRules m_kRules;
	CvArmyTurn m_kTurn;				// all tribes share one, because they act one after the other
};
static CvTribeArmyOwner s_kOwner;

//	--------------------------------------------------------------------------------
/// All who follow the king of a tribe, and himself
static std::vector<int> GetMembers(const Tribe& kTribe)
{
	std::vector<int> viMembers;
	int iLoop = 0;
	CvPlayerAI& kBarbarians = GET_PLAYER(BARBARIAN_PLAYER);
	for(const CvUnit* pUnit = kBarbarians.firstUnit(&iLoop); pUnit != NULL; pUnit = kBarbarians.nextUnit(&iLoop))
	{
		if(pUnit->GetBarbarianTribe() == kTribe.iKing && pUnit->IsCombatUnit() && !pUnit->isDelayedDeath())
			viMembers.push_back(pUnit->GetID());
	}
	return viMembers;
}

//	--------------------------------------------------------------------------------
/// Does a base need everyone who is there? A few enemies who pass by are no reason to stay
static bool IsUnderAttack(const CvCity& kBase)
{
	const int iRange = GC.getBARBARIAN_RAID_DEFENSE_RANGE();
	return 2 * SumStrength(*kBase.plot(), 0, iRange, true) > SumStrength(*kBase.plot(), 0, iRange, false);
}

//	--------------------------------------------------------------------------------
/// The base of the tribe that is the closest to a place
static CvCity* FindBase(const Tribe& kTribe, const CvPlot& kPlace, int* piDistance = NULL)
{
	const std::vector<CvCity*> vpBases = CvBarbarianTribes::GetBases(kTribe);
	CvCity* pBest = NULL;
	int iBestDistance = MAX_INT;
	for(size_t i = 0; i < vpBases.size(); i++)
	{
		const int iDistance = GetDistance(kPlace, *vpBases[i]->plot());
		if(iDistance < iBestDistance)
		{
			iBestDistance = iDistance;
			pBest = vpBases[i];
		}
	}
	if(piDistance != NULL)
		*piDistance = iBestDistance;
	return pBest;
}

//	--------------------------------------------------------------------------------
/// Could a king who appears here go out and take a city of a civilization or a city-state? Early ships do not cross the ocean
bool CvBarbarianTribeAI::HasTarget(const CvPlot& kPlace, bool bShip)
{
	const Scope kScope(s_kOwner);
	CvMap& kMap = GC.getMap();
	const int iMaxSteps = 2 * GC.getBARBARIAN_INVASION_RANGE();
	std::vector<int> viSteps(kMap.numPlots(), -1);
	std::vector<int> viOpen(1, kPlace.GetPlotIndex());
	viSteps[viOpen[0]] = 0;
	for(size_t i = 0; i < viOpen.size(); i++)
	{
		const CvPlot* pPlot = kMap.plotByIndex(viOpen[i]);
		const int iSteps = viSteps[viOpen[i]] + 1;
		for(int iDirection = 0; iSteps <= iMaxSteps && iDirection < NUM_DIRECTION_TYPES; iDirection++)
		{
			const CvPlot* pNext = plotDirection(pPlot->getX(), pPlot->getY(), (DirectionTypes)iDirection);
			if(pNext == NULL || viSteps[pNext->GetPlotIndex()] >= 0)
				continue;
			viSteps[pNext->GetPlotIndex()] = iSteps;
			if(pNext->isCity())
			{
				const PlayerTypes eOwner = pNext->getOwner();
				if(eOwner >= 0 && eOwner < MAX_CIV_PLAYERS && GetDistance(kPlace, *pNext) <= GC.getBARBARIAN_INVASION_RANGE())
					return true;
			}
			else if((bShip ? pNext->isShallowWater() : !pNext->isWater()) && !pNext->isImpassable() && !pNext->isMountain())
			{
				viOpen.push_back(pNext->GetPlotIndex());
			}
		}
	}
	return false;
}

//	--------------------------------------------------------------------------------
//	CAMPAIGNS
//	--------------------------------------------------------------------------------

/// Troops at home who can leave. Every base keeps its guards: those who cannot go along are the first, and then the weakest. If it is known
/// where the others go, the furthest away from there stay instead, because nobody else has to pass them. Siege weapons are the last to stay
static std::vector<int> GetReserves(const Tribe& kTribe, int iGo, const CvPlot* pGoal = NULL)
{
	std::vector<std::pair<int, int> > vBases;							// city, guards
	std::vector<std::vector<std::pair<int, int> > > vvTroops;			// for each of them: order, unit
	const std::vector<int> viMembers = GetMembers(kTribe);
	for(size_t i = 0; i < viMembers.size(); i++)
	{
		const CvUnit* pUnit = FindUnit(viMembers[i]);
		if(pUnit == NULL || pUnit->GetID() == kTribe.iUnitID || pUnit->IsImmobile() || kTribe.kCampaign.HasUnit(pUnit->GetID()))
			continue;
		int iDistance = 0;
		const CvCity* pBase = FindBase(kTribe, *pUnit->plot(), &iDistance);
		if(pBase == NULL || iDistance > GC.getBARBARIAN_TRIBE_GUARD_RANGE())
			continue;
		size_t iBase = 0;
		while(iBase < vBases.size() && vBases[iBase].first != pBase->GetID())
		{
			iBase++;
		}
		if(iBase == vBases.size())
		{
			vBases.push_back(std::make_pair(pBase->GetID(), 0));
			vvTroops.push_back(std::vector<std::pair<int, int> >());
		}
		const bool bGoes = (iGo & (IsShip(*pUnit) ? GO_BY_SEA : GO_BY_LAND)) && !pUnit->isEmbarked() && HealthOf(*pUnit) >= GC.getBARBARIAN_TRIBE_RETURN_PERCENT();
		const int iOrder = (pGoal == NULL) ? -StrengthOf(*pUnit) : (bGoes ? GetWay(*pUnit, *pGoal)[pUnit->plot()->GetPlotIndex()] : -1);
		if(bGoes && (pGoal == NULL || iOrder >= 0))
			vvTroops[iBase].push_back(std::make_pair(IsSiegeWeapon(*pUnit) ? MIN_INT : iOrder, pUnit->GetID()));
		else
			vBases[iBase].second++;
	}

	std::vector<int> viReserves;
	for(size_t iBase = 0; iBase < vBases.size(); iBase++)
	{
		if(IsUnderAttack(*GET_PLAYER(BARBARIAN_PLAYER).getCity(vBases[iBase].first)))
			continue;
		std::sort(vvTroops[iBase].begin(), vvTroops[iBase].end());
		const int iGuards = max(0, CvBarbarianTribes::GetGuards(kTribe, vBases[iBase].first) - vBases[iBase].second);
		for(int i = 0; i + iGuards < (int)vvTroops[iBase].size(); i++)
		{
			viReserves.push_back(vvTroops[iBase][i].second);
		}
	}
	return viReserves;
}

//	--------------------------------------------------------------------------------
/// How many other tribes that go the same way, by land or by sea, are already after this player? Or after this city of his, with a king who is
/// as close to it as ours: nobody stays at home because of one who is still far away
static int CountRivals(const Tribe& kTribe, PlayerTypes ePlayer, const CvCity* pCity = NULL)
{
	const CvUnit* pKing = FindUnit(kTribe.iUnitID);
	const std::vector<Tribe>& vTribes = CvBarbarianTribes::GetTribes();
	int iCount = 0;
	for(size_t i = 0; i < vTribes.size(); i++)
	{
		const Campaign& kCampaign = vTribes[i].kCampaign;
		if(vTribes[i].iKing == kTribe.iKing || !kCampaign.IsActive() || kCampaign.eEnemy != ePlayer || CvBarbarianTribes::IsSeaTribe(vTribes[i]) != CvBarbarianTribes::IsSeaTribe(kTribe))
			continue;
		const CvUnit* pRival = FindUnit(vTribes[i].iUnitID);
		if(pCity == NULL || (kCampaign.iCityID == pCity->GetID() && pRival != NULL && DistanceTo(*pRival, *pCity->plot()) <= DistanceTo(*pKing, *pCity->plot())))
			iCount++;
	}
	return iCount;
}

//	--------------------------------------------------------------------------------
/// Troops for a campaign: those who are out already, and the reserves, as far as they can go there [GO_BY_...]
struct Troops
{
	std::vector<int> aviUnits[4];
	enum Order { MUSTER, PURSUE, REDIRECT };
	Order eOrder;

	Troops(const Tribe& kTribe, Order eOrder_) : eOrder(eOrder_)
	{
		for(int iGo = 1; iGo < 4; iGo++)
		{
			for(size_t i = 0; i < kTribe.kCampaign.viUnits.size(); i++)
			{
				const CvUnit* pUnit = FindUnit(kTribe.kCampaign.viUnits[i]);
				if(pUnit == NULL || (eOrder == REDIRECT && (pUnit->IsImmobile() || HealthOf(*pUnit) < GC.getBARBARIAN_TRIBE_RETURN_PERCENT())))
					continue;
				if(iGo & (IsShip(*pUnit) ? GO_BY_SEA : GO_BY_LAND))
					aviUnits[iGo].push_back(pUnit->GetID());
			}
			const std::vector<int> viReserves = eOrder == MUSTER ? GetReserves(kTribe, iGo) : std::vector<int>();
			aviUnits[iGo].insert(aviUnits[iGo].end(), viReserves.begin(), viReserves.end());
		}
	}
	int GetMost() const
	{
		return (int)max(aviUnits[1].size(), max(aviUnits[2].size(), aviUnits[3].size()));
	}
};

//	--------------------------------------------------------------------------------
/// The cities of civilizations and city-states that a tribe can go for if no more than so many others are after the same one. Optionally only
/// those of one player, or only of those that no other tribe is after. The range counts from its bases, and for an army in the field also from
/// its king
static std::vector<CvCity*> GetTargets(const Tribe& kTribe, const Ways& kWays, int iRange, int iRivals, PlayerTypes eOnly = NO_PLAYER, bool bAlone = false)
{
	std::vector<CvCity*> vpCities;
	const CvUnit* pKing = FindUnit(kTribe.iUnitID);
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_CIV_PLAYERS; iPlayerLoop++)
	{
		const PlayerTypes ePlayer = (PlayerTypes)iPlayerLoop;
		CvPlayerAI& kPlayer = GET_PLAYER(ePlayer);
		if(!kPlayer.isAlive() || !GET_TEAM(BARBARIAN_TEAM).isAtWar(kPlayer.getTeam()) || (eOnly != NO_PLAYER && eOnly != ePlayer) || (bAlone && CountRivals(kTribe, ePlayer) > 0))
			continue;
		int iLoop = 0;
		for(CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
		{
			int iDistance = MAX_INT;
			FindBase(kTribe, *pCity->plot(), &iDistance);
			if(kTribe.kCampaign.IsActive())
				iDistance = min(iDistance, DistanceTo(*pKing, *pCity->plot()));
			const int iGo = GetWaysTo(kTribe.kCampaign, *pCity, kWays);
			if(iDistance > iRange || iGo == 0 || CountRivals(kTribe, ePlayer, pCity) > iRivals)
				continue;
			if(kWays.aviCosts[(iGo & GO_BY_LAND) ? 0 : 1][pCity->plot()->GetPlotIndex()] <= GetMaxCost(iRange))
				vpCities.push_back(pCity);
		}
	}
	return vpCities;
}

//	--------------------------------------------------------------------------------
/// A city-state is worth more to a tribe than a civilization: what it costs to get one of its cities, in turns or the like, counts less.
/// In hundredths
static int Discount(const CvCity& kCity, int iCost)
{
	return GET_PLAYER(kCity.getOwner()).isMinorCiv() ? (int)((__int64)iCost * 10000 / max(1, GC.getBARBARIAN_INVASION_MINOR_PERCENT())) : iCost * 100;
}

//	--------------------------------------------------------------------------------
/// Can this unit walk or sail to a city from where it is?
static bool CanReach(const CvUnit& kUnit, const CvCity& kCity)
{
	return GetWay(kUnit, *kCity.plot())[kUnit.plot()->GetPlotIndex()] >= 0;
}

//	--------------------------------------------------------------------------------
static bool CanTakeCities(const CvUnit& kUnit)
{
	return kUnit.IsCanAttackWithMove() && !kUnit.isNoCapture();
}

//	--------------------------------------------------------------------------------
/// The one of these cities that the troops would take soonest, the march included, or NULL if every siege takes longer than this. The
/// cities of city-states count as if they fell sooner
static CvCity* FindCityToTake(const Tribe& kTribe, const Troops& kTroops, const Ways& kWays, const std::vector<CvCity*>& vpCities, int iMinUnits, int iMaxTurns)
{
	CvCity* pBest = NULL;
	int iBestScore = MAX_INT;
	for(size_t i = 0; i < vpCities.size(); i++)
	{
		CvCity* pCity = vpCities[i];
		std::vector<int> viUnits = kTroops.aviUnits[GetWaysTo(kTribe.kCampaign, *pCity, kWays)];
		// The army's path starts in the middle of the column. Stragglers may have no path of their own.
		if(kTroops.eOrder == Troops::REDIRECT && (int)viUnits.size() >= iMinUnits)
		{
			// The king can take the city himself if he is as fit as at the start of a campaign, but he does not count as one of the troops
			const CvUnit& kKing = *FindUnit(kTribe.iUnitID);
			bool bCanCapture = CanTakeCities(kKing) && !kKing.IsImmobile() && HealthOf(kKing) >= GC.getBARBARIAN_KING_HEALTH_PERCENT() && CanReach(kKing, *pCity);
			for(size_t j = viUnits.size(); j-- > 0;)
			{
				const CvUnit& kUnit = *FindUnit(viUnits[j]);
				if(!CanReach(kUnit, *pCity))
					viUnits.erase(viUnits.begin() + j);
				else if(CanTakeCities(kUnit))
					bCanCapture = true;
			}
			if(!bCanCapture)
				continue;
		}
		if((int)viUnits.size() < iMinUnits)
			continue;
		viUnits.push_back(kTribe.iUnitID);
		const int iMarchTurns = GetMarchTurns(kTribe.kCampaign, *pCity, kWays);
		const int iTurns = EstimateSiege(kTribe.kCampaign, viUnits, *pCity, kWays, iMarchTurns);
		// Two tribes rather go after two players than after the same
		const int iScore = Discount(*pCity, iTurns + iMarchTurns + (CountRivals(kTribe, pCity->getOwner()) > 0 ? 5 : 0));
		if(iTurns <= iMaxTurns && iScore < iBestScore)
		{
			iBestScore = iScore;
			pBest = pCity;
		}
	}
	return pBest;
}

//	--------------------------------------------------------------------------------
/// So many other tribes may be after the same city. Before it there is not much room for two armies, so everyone first looks for a city of
/// his own, but who finds none rather helps another tribe than stay at home
static int GetMaxRivals()
{
	return max(0, GC.getBARBARIAN_INVASION_TRIBES_PER_CITY() - 1);
}

//	--------------------------------------------------------------------------------
/// The city within reach of an invasion that the troops would take soonest, or NULL. Optionally only one of this player
static CvCity* FindCityToInvade(const Tribe& kTribe, const Troops& kTroops, const Ways& kWays, int iMinUnits, PlayerTypes eOnly = NO_PLAYER, const CvCity* pExcept = NULL)
{
	CvCity* pCity = NULL;
	for(int iRivals = 0; pCity == NULL && iRivals <= GetMaxRivals(); iRivals++)
	{
		std::vector<CvCity*> vpCities = GetTargets(kTribe, kWays, GC.getBARBARIAN_INVASION_RANGE(), iRivals, eOnly);
		vpCities.erase(std::remove(vpCities.begin(), vpCities.end(), pExcept), vpCities.end());
		pCity = FindCityToTake(kTribe, kTroops, kWays, vpCities, iMinUnits, GC.getBARBARIAN_INVASION_SIEGE_TURNS());
	}
	return pCity;
}

//	--------------------------------------------------------------------------------
/// The one of these cities with the most loot around it for the march and the defenders, or NULL. Those of city-states count as nearer and
/// weaker. Siege weapons do not count, because they neither plunder nor fight there
static CvCity* FindCityToRaid(const Tribe& kTribe, const Troops& kTroops, const Ways& kWays, const std::vector<CvCity*>& vpCities)
{
	CvCity* pBest = NULL;
	int iBestScore = MAX_INT;
	for(size_t i = 0; i < vpCities.size(); i++)
	{
		const CvCity& kCity = *vpCities[i];
		std::vector<int> viUnits = kTroops.aviUnits[GetWaysTo(kTribe.kCampaign, kCity, kWays)];
		viUnits.erase(std::remove_if(viUnits.begin(), viUnits.end(), [](int iUnitID) { return IsSiegeWeapon(*FindUnit(iUnitID)); }), viUnits.end());
		if((int)viUnits.size() < GC.getBARBARIAN_RAID_MIN_UNITS())
			continue;
		const int iLoot = CountLootFor(viUnits, kCity);
		int iStrength = 1;
		for(size_t iUnit = 0; iUnit < viUnits.size(); iUnit++)
		{
			iStrength += StrengthOf(*FindUnit(viUnits[iUnit]));
		}
		const int iDefense = kCity.getStrengthValue() / 2 + SumStrength(*kCity.plot(), 1, GC.getBARBARIAN_RAID_DEFENSE_RANGE(), true);
		const int iCost = GetMarchTurns(kTribe.kCampaign, kCity, kWays) + (int)((__int64)iDefense * 10 / iStrength) + (CountRivals(kTribe, kCity.getOwner()) > 0 ? 5 : 0);
		const int iScore = Discount(kCity, iCost) - 200 * min(iLoot, 6);
		if(iLoot > 0 && iDefense < iStrength && iScore < iBestScore)
		{
			iBestScore = iScore;
			pBest = vpCities[i];
		}
	}
	return pBest;
}

//	--------------------------------------------------------------------------------
/// How long to look for other targets while the army is still fit and making progress
static int GetCommitTurns(const Tribe& kTribe, const CvCity& kCity, const Ways& kWays)
{
	return ScaledTurns(GC.getBARBARIAN_INVASION_COMMIT_TURNS()) + (IsOverseas(kTribe.kCampaign, kCity) ? GetMarchTurns(kTribe.kCampaign, kCity, kWays) : 0);
}

//	--------------------------------------------------------------------------------
/// Warn the civilization that this tribe is coming. For a city-state its ally is warned
static void Warn(const Tribe& kTribe, const CvCity& kCity)
{
	const bool bInvasion = kTribe.kCampaign.eStrategy == CvFieldArmy::STRATEGY_INVADE;
	const CvUnit* pKing = FindUnit(kTribe.iUnitID);
	CvPlayerAI& kOwner = GET_PLAYER(kCity.getOwner());
	const bool bAlly = kOwner.isMinorCiv();
	const PlayerTypes eWarned = bAlly ? kOwner.GetMinorCivAI()->GetAlly() : kOwner.GetID();
	CvNotifications* pNotifications = (eWarned != NO_PLAYER) ? GET_PLAYER(eWarned).GetNotifications() : NULL;
	if(pNotifications == NULL || pKing == NULL)
		return;
	const char* szMessage = !bInvasion ? "TXT_KEY_NOTIFICATION_BARBARIAN_RAID" : bAlly ? "TXT_KEY_NOTIFICATION_BARBARIAN_INVASION_ALLY" : "TXT_KEY_NOTIFICATION_BARBARIAN_INVASION";
	if(bInvasion && !bAlly && CvBarbarianTribes::KeepsCities())
		szMessage = "TXT_KEY_NOTIFICATION_BARBARIAN_INVASION_KEEP";
	const char* szSummary = !bInvasion ? "TXT_KEY_NOTIFICATION_SUMMARY_BARBARIAN_RAID" : bAlly ? "TXT_KEY_NOTIFICATION_SUMMARY_BARBARIAN_INVASION_ALLY" : "TXT_KEY_NOTIFICATION_SUMMARY_BARBARIAN_INVASION";
	Localization::String strMessage = Localization::Lookup(szMessage);
	strMessage << pKing->getUnitInfo().GetTextKey() << kCity.getNameKey();
	Localization::String strSummary = Localization::Lookup(szSummary);
	pNotifications->Add(NOTIFICATION_BARBARIAN, strMessage.toUTF8(), strSummary.toUTF8(), kCity.getX(), kCity.getY(), -1);
}

//	--------------------------------------------------------------------------------
/// Allow the first march and one siege. Changing course without a victory costs time from the same allowance.
static int GetStallTurns()
{
	return max(1, ScaledTurns(GC.getBARBARIAN_INVASION_SIEGE_TURNS()));
}

static void SetInvasionTarget(Tribe& kTribe, const CvCity& kCity, const Ways& kWays, bool bFresh)
{
	CvBarbarianTribes::Invasion& kInvasion = kTribe.kInvasion;
	if(bFresh || kInvasion.iStallUntil < 0)
		kInvasion.iStallUntil = GC.getGame().getGameTurn() + GetMarchTurns(kTribe.kCampaign, kCity, kWays) + GetStallTurns();
	kInvasion.iBestDamage = kCity.getDamage();
	kInvasion.bTookTarget = false;
}

//	--------------------------------------------------------------------------------
/// The troops who are out already and the reserves go for a city
static void StartCampaign(Tribe& kTribe, CvBarbarianTribes::Strategy eStrategy, const CvCity& kCity, const Ways& kWays)
{
	Campaign& kCampaign = kTribe.kCampaign;
	const std::vector<int> viReserves = GetReserves(kTribe, GetWaysTo(kTribe.kCampaign, kCity, kWays), kCity.plot());
	kCampaign.viUnits.insert(kCampaign.viUnits.end(), viReserves.begin(), viReserves.end());
	kCampaign.eStrategy = eStrategy;
	if(eStrategy == CvFieldArmy::STRATEGY_INVADE)
		SetInvasionTarget(kTribe, kCity, kWays, true);
	kCampaign.iCommitUntil = GC.getGame().getGameTurn() + GetCommitTurns(kTribe, kCity, kWays);
	MarchTo(kTribe.kCampaign, kCity, kWays);
	kCampaign.iStrength = 0;
	for(size_t i = 0; i < kCampaign.viUnits.size(); i++)
	{
		kCampaign.iStrength += StrengthOf(*FindUnit(kCampaign.viUnits[i]));
	}
	CvSiegeLog::Begin(CvSiegeLog::WHO_TRIBE, BARBARIAN_PLAYER, kTribe.iKing, kCity, kCampaign.eStrategy, (int)kCampaign.viUnits.size(), kCampaign.iStrength);
	Warn(kTribe, kCity);
}

//	--------------------------------------------------------------------------------
// SiegeLog E for a tribe. 1 is the death of its king, logged in CvBarbarianTribes.
enum CampaignEnd { END_NORMAL = 0, END_TOO_FEW_READY = 2, END_STALLED = 3 };

/// Even a king holding a capital has to regroup after breaking off an unsuccessful invasion.
static void EndCampaign(Tribe& kTribe, CampaignEnd eReason = END_NORMAL)
{
	CvSiegeLog::End(CvSiegeLog::WHO_TRIBE, BARBARIAN_PLAYER, kTribe.iKing, kTribe.kCampaign.eEnemy, kTribe.kCampaign.iCityID, (int)kTribe.kCampaign.viUnits.size(), kTribe.kCampaign.iStrength, eReason);
	bool bCapital = false;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		bCapital = bCapital || CvBarbarianTribes::HoldsCapitalOf(kTribe, (PlayerTypes)iPlayerLoop);
	}
	kTribe.kCampaign = Campaign();
	kTribe.kInvasion = CvBarbarianTribes::Invasion();
	kTribe.kCampaign.iNextTurn = GC.getGame().getGameTurn() + (bCapital && eReason == END_NORMAL ? 0 : ScaledTurns(GC.getBARBARIAN_TRIBE_PAUSE_TURNS()));
}

//	--------------------------------------------------------------------------------
/// A tribe on land that has no city left to go for on its landmass, however strong they are, crosses the sea as soon as barbarians can. This
/// finds the city overseas that the troops would take soonest, or NULL. The ways lead to these places, or to the army with none of them
static CvCity* FindCityOverseas(const Tribe& kTribe, const Troops& kTroops, const Ways& kWaysOnLand, const std::vector<int>& viPlaces, Ways& kWays, const CvCity* pExcept = NULL)
{
	if(CvBarbarianTribes::IsSeaTribe(kTribe) || !GET_TEAM(BARBARIAN_TEAM).canEmbark() || !GetTargets(kTribe, kWaysOnLand, GC.getBARBARIAN_INVASION_FAR_RANGE(), MAX_INT).empty())
		return NULL;
	// Only those who were in friendly territory at that time learned it from the technology
	const std::vector<int> viMembers = GetMembers(kTribe);
	const PromotionTypes ePromotion = GET_PLAYER(BARBARIAN_PLAYER).GetEmbarkationPromotion();
	for(size_t i = 0; i < viMembers.size(); i++)
	{
		CvUnit* pUnit = FindUnit(viMembers[i]);
		if(!IsShip(*pUnit) && !pUnit->CanEverEmbark() && ::IsPromotionValidForUnitCombatType(ePromotion, pUnit->getUnitType()))
			pUnit->setHasPromotion(ePromotion, true);
	}
	if(!FindUnit(kTribe.iUnitID)->CanEverEmbark())
		return NULL;

	kWays = Ways();
	if(viPlaces.empty())
		MeasureWaysOfArmy(kTribe.kCampaign, kWays, true);
	else
		MeasureWays(viPlaces, viMembers, kWays, true);
	CvCity* pCity = NULL;
	for(int iRivals = 0; pCity == NULL && iRivals <= GetMaxRivals(); iRivals++)
	{
		std::vector<CvCity*> vpCities = GetTargets(kTribe, kWays, GC.getBARBARIAN_INVASION_FAR_RANGE(), iRivals);
		vpCities.erase(std::remove(vpCities.begin(), vpCities.end(), pExcept), vpCities.end());
		pCity = FindCityToTake(kTribe, kTroops, kWays, vpCities, GC.getBARBARIAN_INVASION_MIN_UNITS(), GC.getBARBARIAN_INVASION_SIEGE_TURNS());
	}
	return pCity;
}

//	--------------------------------------------------------------------------------
/// The king is at home. Are there enough troops for a campaign, and a city that is worth it?
static void PrepareCampaign(Tribe& kTribe)
{
	CvGame& kGame = GC.getGame();
	const CvUnit* pKing = FindUnit(kTribe.iUnitID);
	int iDistance = 0;
	const CvCity* pHome = FindBase(kTribe, *pKing->plot(), &iDistance);
	// Until the release turn no barbarian can enter the land of a civilization
	if(kGame.getGameTurn() < kTribe.kCampaign.iNextTurn || kGame.getGameTurn() < kGame.GetBarbarianReleaseTurn())
		return;
	if(iDistance > GC.getBARBARIAN_TRIBE_GUARD_RANGE() || HealthOf(*pKing) < GC.getBARBARIAN_KING_HEALTH_PERCENT() || IsUnderAttack(*pHome))
		return;
	const Troops kTroops(kTribe, Troops::MUSTER);
	if(kTroops.GetMost() < min(GC.getBARBARIAN_RAID_MIN_UNITS(), GC.getBARBARIAN_INVASION_MIN_UNITS()))
		return;

	const std::vector<CvCity*> vpBases = CvBarbarianTribes::GetBases(kTribe);
	std::vector<int> viPlaces;
	for(size_t i = 0; i < vpBases.size(); i++)
	{
		viPlaces.push_back(vpBases[i]->plot()->GetPlotIndex());
	}
	Ways kWays;
	MeasureWays(viPlaces, GetMembers(kTribe), kWays);

	// If there is no civilization or city-state nearby any more, they go further, but not all of them after the same
	const bool bFar = GetTargets(kTribe, kWays, GC.getBARBARIAN_INVASION_RANGE(), GetMaxRivals()).empty();
	std::vector<CvCity*> vpCities;
	if(bFar)
		vpCities = GetTargets(kTribe, kWays, GC.getBARBARIAN_INVASION_FAR_RANGE(), 0, NO_PLAYER, true);
	const int iMinUnits = GC.getBARBARIAN_INVASION_MIN_UNITS();
	const CvCity* pCity = bFar ? FindCityToTake(kTribe, kTroops, kWays, vpCities, iMinUnits, GC.getBARBARIAN_INVASION_SIEGE_TURNS())
	                           : FindCityToInvade(kTribe, kTroops, kWays, iMinUnits);
	if(pCity != NULL)
	{
		StartCampaign(kTribe, CvFieldArmy::STRATEGY_INVADE, *pCity, kWays);
		return;
	}
	const bool bSea = CvBarbarianTribes::IsSeaTribe(kTribe);
	for(int iRivals = 0; pCity == NULL && iRivals <= GetMaxRivals(); iRivals++)
	{
		if(!bSea || !bFar)
			vpCities = GetTargets(kTribe, kWays, bSea ? GC.getBARBARIAN_INVASION_RANGE() : GC.getBARBARIAN_RAID_RANGE(), iRivals);
		pCity = FindCityToRaid(kTribe, kTroops, kWays, vpCities);
	}
	if(pCity != NULL)
	{
		StartCampaign(kTribe, CvFieldArmy::STRATEGY_RAID, *pCity, kWays);
		return;
	}
	Ways kWaysOverseas;
	pCity = FindCityOverseas(kTribe, kTroops, kWays, viPlaces, kWaysOverseas);
	if(pCity != NULL)
		StartCampaign(kTribe, CvFieldArmy::STRATEGY_INVADE, *pCity, kWaysOverseas);
}

//	--------------------------------------------------------------------------------
static void ReviewRaid(Tribe& kTribe)
{
	// If the raiders and those who have been trained in the meantime are enough to take a city, this is an invasion from now on
	Campaign& kCampaign = kTribe.kCampaign;
	const Troops kTroops(kTribe, Troops::MUSTER);
	if(kTroops.GetMost() >= GC.getBARBARIAN_INVASION_MIN_UNITS())
	{
		Ways kWays;
		MeasureWaysOfArmy(kTribe.kCampaign, kWays);
		const CvCity* pCity = FindCityToInvade(kTribe, kTroops, kWays, GC.getBARBARIAN_INVASION_MIN_UNITS());
		if(pCity != NULL)
		{
			StartCampaign(kTribe, CvFieldArmy::STRATEGY_INVADE, *pCity, kWays);
			return;
		}
	}

	int iStrength = 0;
	for(size_t i = 0; i < kCampaign.viUnits.size(); i++)
	{
		iStrength += StrengthOf(*FindUnit(kCampaign.viUnits[i]));
	}
	const CvCity* pCity = GetTarget(kTribe.kCampaign);
	if(pCity == NULL || (__int64)iStrength * 100 <= (__int64)kCampaign.iStrength * (100 - GC.getBARBARIAN_RAID_LOSS_PERCENT()))
	{
		EndCampaign(kTribe);
	}
	else if(kCampaign.ePhase == CvFieldArmy::PHASE_MARCH)
	{
		if(HasGathered(kTribe.kCampaign))
		{
			SetPhase(kCampaign, CvFieldArmy::PHASE_ATTACK);
			CvSiegeLog::Attack(CvSiegeLog::WHO_TRIBE, BARBARIAN_PLAYER, kTribe.iKing, *pCity, (int)kCampaign.viUnits.size(), kCampaign.iStrength);
		}
	}
	else if(GC.getGame().getGameTurn() >= kCampaign.iPhaseTurn + ScaledTurns(GC.getBARBARIAN_RAID_TURNS()) || CountLootFor(kCampaign.viUnits, *pCity) == 0)
	{
		EndCampaign(kTribe);
	}
}

//	--------------------------------------------------------------------------------
/// Those who have been trained in the meantime follow the army in groups
static void SendReinforcements(Tribe& kTribe, const CvCity& kCity)
{
	Campaign& kCampaign = kTribe.kCampaign;
	const int iGo = ((kCampaign.iLandMeeting >= 0) ? GO_BY_LAND : 0) | ((kCampaign.iSeaMeeting >= 0) ? GO_BY_SEA : 0);
	const std::vector<int> viReserves = GetReserves(kTribe, iGo, kCity.plot());
	if((int)viReserves.size() >= GC.getBARBARIAN_INVASION_REINFORCEMENTS())
		kCampaign.viUnits.insert(kCampaign.viUnits.end(), viReserves.begin(), viReserves.end());
}

//	--------------------------------------------------------------------------------
/// A city that they hold needs guards. The weakest of the troops beside it stay there, siege weapons last, as long as enough are left to go on
static void LeaveGuards(Tribe& kTribe)
{
	std::vector<int>& viUnits = kTribe.kCampaign.viUnits;
	for(size_t i = 0; i < kTribe.viHeld.size(); i++)
	{
		const CvCity* pCity = GET_PLAYER(BARBARIAN_PLAYER).getCity(kTribe.viHeld[i]);
		if(pCity == NULL)
			continue;
		int iGuards = 0;
		std::vector<std::pair<int, int> > vTroops;
		const std::vector<int> viMembers = GetMembers(kTribe);
		for(size_t iMember = 0; iMember < viMembers.size(); iMember++)
		{
			const CvUnit& kUnit = *FindUnit(viMembers[iMember]);
			if(kUnit.GetID() == kTribe.iUnitID || DistanceTo(kUnit, *pCity->plot()) > GC.getBARBARIAN_RAID_DEFENSE_RANGE())
				continue;
			if(!kTribe.kCampaign.HasUnit(kUnit.GetID()))
				iGuards++;
			else
				vTroops.push_back(std::make_pair(IsSiegeWeapon(kUnit) ? MAX_INT : StrengthOf(kUnit), kUnit.GetID()));
		}
		std::sort(vTroops.begin(), vTroops.end());
		for(size_t iTroop = 0; iTroop < vTroops.size() && iGuards < CvBarbarianTribes::GetGuards(kTribe, pCity->GetID()) && (int)viUnits.size() > GC.getBARBARIAN_INVASION_RETREAT_UNITS() + 1; iTroop++, iGuards++)
		{
			viUnits.erase(std::remove(viUnits.begin(), viUnits.end(), vTroops[iTroop].second), viUnits.end());
		}
	}
}

//	--------------------------------------------------------------------------------
enum NextTarget { TARGET_FOUND, TARGET_NONE, TARGET_TOO_FEW };

/// Only the tribe that took its objective can pursue with a small force or wait outside the next city.
/// A blocked army has to meet the launch requirements again, with the troops it actually has in the field.
static NextTarget GoOnWith(Tribe& kTribe, const CvCity* pExcept)
{
	LeaveGuards(kTribe);
	const bool bPursuit = kTribe.kInvasion.bTookTarget;
	const int iMinUnits = bPursuit ? 1 : GC.getBARBARIAN_INVASION_MIN_UNITS();
	const Troops kTroops(kTribe, bPursuit ? Troops::PURSUE : Troops::REDIRECT);
	if(kTroops.GetMost() < iMinUnits)
		return bPursuit ? TARGET_NONE : TARGET_TOO_FEW;
	const PlayerTypes eEnemy = kTribe.kCampaign.eEnemy;
	Ways kWays;
	MeasureWaysOfArmy(kTribe.kCampaign, kWays);
	const CvCity* pCity = FindCityToInvade(kTribe, kTroops, kWays, iMinUnits, eEnemy, pExcept);
	if(pCity == NULL)
		pCity = FindCityToInvade(kTribe, kTroops, kWays, iMinUnits, NO_PLAYER, pExcept);
	if(pCity == NULL && bPursuit)
		pCity = FindCityToTake(kTribe, kTroops, kWays, GetTargets(kTribe, kWays, GC.getBARBARIAN_INVASION_RANGE(), 0, eEnemy), 1, NEVER);
	if(pCity == NULL)
	{
		Ways kWaysOverseas;
		pCity = FindCityOverseas(kTribe, kTroops, kWays, std::vector<int>(), kWaysOverseas, pExcept);
		if(pCity != NULL)
			kWays = kWaysOverseas;
	}
	if(pCity == NULL)
		return TARGET_NONE;
	if(bPursuit)
		kTribe.kCampaign.iCommitUntil = GC.getGame().getGameTurn() + GetCommitTurns(kTribe, *pCity, kWays);
	SetInvasionTarget(kTribe, *pCity, kWays, bPursuit);
	MarchTo(kTribe.kCampaign, *pCity, kWays);
	CvSiegeLog::Begin(CvSiegeLog::WHO_TRIBE, BARBARIAN_PLAYER, kTribe.iKing, *pCity, kTribe.kCampaign.eStrategy, (int)kTribe.kCampaign.viUnits.size(), kTribe.kCampaign.iStrength);
	Warn(kTribe, *pCity);
	return TARGET_FOUND;
}

//	--------------------------------------------------------------------------------
/// Called both immediately after combat and at the next review if somebody else took the city.
static void TakeNextCity(Tribe& kTribe)
{
	const CvBarbarianTribes::Invasion& kInvasion = kTribe.kInvasion;
	if(!kInvasion.bTookTarget && kInvasion.iStallUntil >= 0 && GC.getGame().getGameTurn() >= kInvasion.iStallUntil)
	{
		EndCampaign(kTribe, END_STALLED);
		return;
	}
	const NextTarget eResult = GoOnWith(kTribe, NULL);
	if(eResult != TARGET_FOUND)
		EndCampaign(kTribe, eResult == TARGET_TOO_FEW ? END_TOO_FEW_READY : END_NORMAL);
}

//	--------------------------------------------------------------------------------
/// Check even while gathering. A fresh order or damage that the city heals between turns buys no extra time.
static bool HasStalled(Tribe& kTribe, const CvCity& kCity)
{
	CvBarbarianTribes::Invasion& kInvasion = kTribe.kInvasion;
	const int iTurn = GC.getGame().getGameTurn();
	if(kInvasion.iStallUntil < 0) // An invasion in a save from before version 7
	{
		kInvasion.iStallUntil = iTurn + GetStallTurns();
		kInvasion.iBestDamage = kCity.getDamage();
	}
	if(kCity.getDamage() > kInvasion.iBestDamage)
	{
		kInvasion.iBestDamage = kCity.getDamage();
		kInvasion.iStallUntil = max(kInvasion.iStallUntil, iTurn + GetStallTurns());
	}
	return iTurn >= kInvasion.iStallUntil;
}

//	--------------------------------------------------------------------------------
static void ReviewInvasion(Tribe& kTribe)
{
	Campaign& kCampaign = kTribe.kCampaign;
	// The king may have taken a city before any of his troops were near enough to stay there
	if(CvBarbarianTribes::KeepsCities())
		LeaveGuards(kTribe);
	CvCity* pCity = GetTarget(kTribe.kCampaign);
	if(pCity != NULL)
		SendReinforcements(kTribe, *pCity);
	if((int)kCampaign.viUnits.size() < GC.getBARBARIAN_INVASION_RETREAT_UNITS())
	{
		EndCampaign(kTribe);
		return;
	}
	if(pCity == NULL)
	{
		TakeNextCity(kTribe);
		return;
	}
	if(HasStalled(kTribe, *pCity))
	{
		EndCampaign(kTribe, END_STALLED);
		return;
	}

	const bool bMarch = kCampaign.ePhase == CvFieldArmy::PHASE_MARCH;
	if(bMarch && !HasGathered(kTribe.kCampaign))
		return;
	// A siege that has begun goes on even if it takes longer than expected, but not forever
	const int iTurn = GC.getGame().getGameTurn();
	const int iMaxTurns = GC.getBARBARIAN_INVASION_SIEGE_TURNS() * (bMarch ? 1 : 2);
	const bool bTooLong = !bMarch && iTurn >= kCampaign.iPhaseTurn + iMaxTurns;
	Ways kWays;
	MeasureWaysOfArmy(kTribe.kCampaign, kWays, IsOverseas(kTribe.kCampaign, *pCity));
	if(!bTooLong && EstimateSiege(kTribe.kCampaign, GetBesiegers(kTribe.kCampaign, *pCity->plot()), *pCity, kWays) <= iMaxTurns)
	{
		if(bMarch)
		{
			SetPhase(kCampaign, CvFieldArmy::PHASE_ATTACK);
			CvSiegeLog::Attack(CvSiegeLog::WHO_TRIBE, BARBARIAN_PLAYER, kTribe.iKing, *pCity, (int)kCampaign.viUnits.size(), kCampaign.iStrength);
		}
		return;
	}
	const NextTarget eResult = GoOnWith(kTribe, pCity);
	if(eResult == TARGET_FOUND)
		return;
	// A thin column can finish its march to the original city. Once an attack has failed,
	// it must regroup if there are too few fit troops to attack another city.
	if(eResult == TARGET_TOO_FEW && !bMarch)
		EndCampaign(kTribe, END_TOO_FEW_READY);
	else if(iTurn >= kCampaign.iCommitUntil)
		EndCampaign(kTribe);
	else if(!bMarch)
		SetPhase(kCampaign, CvFieldArmy::PHASE_MARCH);
}

//	--------------------------------------------------------------------------------
/// Once per turn a king decides what his tribe is up to
static void MakePlans(Tribe& kTribe)
{
	RemoveFallen(kTribe.kCampaign);
	if(kTribe.kCampaign.eStrategy == CvFieldArmy::STRATEGY_INVADE)
		ReviewInvasion(kTribe);
	else if(kTribe.kCampaign.eStrategy == CvFieldArmy::STRATEGY_RAID)
		ReviewRaid(kTribe);
	if(!kTribe.kCampaign.IsActive())
		PrepareCampaign(kTribe);
}

//	--------------------------------------------------------------------------------
/// Without a campaign they fight those who come close to their city. Who is still on his way there strikes at what is close to himself
static bool StrikeAtHome(CvUnit* pUnit, const Reach& kReach, const CvPlot& kHome, int iRange, bool bCatch)
{
	const bool bThere = DistanceTo(*pUnit, kHome) <= GC.getBARBARIAN_TRIBE_GUARD_RANGE();
	return Strike(pUnit, kReach, bThere ? kHome : *pUnit->plot(), bThere ? iRange : 2, bCatch);
}

//	--------------------------------------------------------------------------------
/// One of those who stay by a base
static bool StepGuard(const Tribe& kTribe, CvUnit* pUnit, const CvCity& kBase)
{
	const CvPlot& kHome = *kBase.plot();
	const Reach kReach(*pUnit, MustCross(*pUnit, kHome));
	const bool bWeapon = IsSiegeWeapon(*pUnit);
	if(bWeapon ? (!IsInDanger(*pUnit, *pUnit->plot()) && ShootAtUnits(pUnit)) : StrikeAtHome(pUnit, kReach, kHome, GC.getBARBARIAN_TRIBE_GUARD_RANGE(), true))
		return true;

	// One of those on land holds the city, unless the king is there. The places next to it are for the wounded, who heal there
	const CvUnit* pKing = FindUnit(kTribe.iUnitID);
	const bool bKingsPlace = pKing != NULL && !IsShip(*pKing) && !kTribe.kCampaign.IsActive() && kBase.GetID() == CvBarbarianTribes::GetBases(kTribe)[0]->GetID();
	const bool bHolds = !IsShip(*pUnit) && !bKingsPlace && HasRoom(kHome, *pUnit);
	const bool bHurt = pUnit->getDamage() > 0 && GC.getBARBARIAN_KING_CITY_HEAL() > 0;
	const std::vector<int>& viCosts = GetWay(*pUnit, kHome);
	const auto kRate = [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		const int iDistance = GetDistance(kPlot, kHome);
		if(iCost < 0 || (iDistance == 0 && !bHolds))
			return MAX_INT;
		const int iAlone = (bWeapon && GetProtectionCost(*pUnit, kPlot) >= COST_ALONE) ? COST_ALONE : 0;
		if(bHolds || iDistance > 3 || !IsAshore(*pUnit, kPlot, kHome))
			return iCost + iAlone;
		return iAlone + ((bHurt ? iDistance == 1 : iDistance > 1) ? 0 : 1);
	};
	return bWeapon ? GoOrChangeSafely(pUnit, kReach, kRate) : GoOrChange(pUnit, kReach, kRate);
}

//	--------------------------------------------------------------------------------
/// While a king is out, others stay in his city. One of them leaves when he returns
static void MakeRoomForKing(const CvUnit& kKing, const CvPlot& kHome)
{
	for(int iI = kHome.getNumUnits() - 1; iI >= 0 && kHome.getNumFriendlyUnitsOfType(&kKing) >= kHome.getUnitLimit(); iI--)
	{
		CvUnit* pLoopUnit = kHome.getUnitByIndex(iI);
		if(pLoopUnit == NULL || pLoopUnit->isDelayedDeath() || !pLoopUnit->canMove() || !pLoopUnit->AreUnitsOfSameType(kKing))
			continue;
		for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
		{
			const CvPlot* pPlot = plotDirection(kHome.getX(), kHome.getY(), (DirectionTypes)iDirection);
			if(pPlot != NULL && pPlot->isWater() == IsShip(*pLoopUnit) && pLoopUnit->canMoveInto(*pPlot, CvUnit::MOVEFLAG_DESTINATION))
			{
				pLoopUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pPlot->getX(), pPlot->getY());
				break;
			}
		}
	}
}

//	--------------------------------------------------------------------------------
/// Without a campaign the king strikes at what comes close to his city, and returns to it
static bool StepKingHome(CvUnit* pKing, const CvCity& kBase)
{
	const CvPlot& kHome = *kBase.plot();
	if(StrikeAtHome(pKing, Reach(*pKing), kHome, GC.getBARBARIAN_KING_LEASH(), false))
		return true;
	if(pKing->atPlot(kHome))
		return false;
	MakeRoomForKing(*pKing, kHome);
	const std::vector<int>& viCosts = GetWay(*pKing, kHome);
	return GoOrChangeSafely(pKing, Reach(*pKing, MustCross(*pKing, kHome)), [&](const CvPlot& kPlot) -> int
	{
		const int iCost = viCosts[kPlot.GetPlotIndex()];
		return (iCost >= 0) ? iCost : MAX_INT;
	});
}

//	--------------------------------------------------------------------------------
//	THE KING'S ANSWERS
//	--------------------------------------------------------------------------------

static Tribe* FindLedTribe(int iKing);

/// The tribe whose campaign this is. The army code hands back the campaign that it was given, and that is always the one inside a tribe
static Tribe* FindTribeOf(const CvFieldArmy& kArmy)
{
	const std::vector<Tribe>& vTribes = CvBarbarianTribes::GetTribes();
	for(size_t i = 0; i < vTribes.size(); i++)
	{
		if(&vTribes[i].kCampaign == &kArmy)
			return const_cast<Tribe*>(&vTribes[i]);
	}
	CvAssertMsg(false, "The army code asks about a campaign that is no tribe's");
	return NULL;
}

//	--------------------------------------------------------------------------------
/// All tribes, by the numbers of their kings
void CvTribeArmyOwner::GetArmies(std::vector<int>& viArmies) const
{
	const std::vector<Tribe>& vTribes = CvBarbarianTribes::GetTribes();
	for(size_t i = 0; i < vTribes.size(); i++)
	{
		viArmies.push_back(vTribes[i].iKing);
	}
}

//	--------------------------------------------------------------------------------
/// The campaign of a tribe, by the number of its king. With bMustLead only if the king can still give orders
CvFieldArmy* CvTribeArmyOwner::FindArmy(int iArmyID, bool bMustLead)
{
	Tribe* pTribe = bMustLead ? FindLedTribe(iArmyID) : CvBarbarianTribes::FindTribe(iArmyID);
	return (pTribe != NULL) ? &pTribe->kCampaign : NULL;
}

//	--------------------------------------------------------------------------------
/// The campaign of the unit's tribe, also for a unit that stays at home
const CvFieldArmy* CvTribeArmyOwner::FindArmyOf(const CvUnit& kUnit) const
{
	const Tribe* pTribe = CvBarbarianTribes::FindTribe(kUnit);
	return (pTribe != NULL) ? &pTribe->kCampaign : NULL;
}

//	--------------------------------------------------------------------------------
/// The king
int CvTribeArmyOwner::GetLeader(const CvFieldArmy& kArmy) const
{
	const Tribe* pTribe = FindTribeOf(kArmy);
	return (pTribe != NULL) ? pTribe->iUnitID : -1;
}

//	--------------------------------------------------------------------------------
/// All who follow the king, and himself
void CvTribeArmyOwner::GetMembers(const CvFieldArmy& kArmy, std::vector<int>& viMembers) const
{
	viMembers.clear();
	const Tribe* pTribe = FindTribeOf(kArmy);
	if(pTribe != NULL)
		::GetMembers(*pTribe).swap(viMembers);		// handed over, not copied: the 32-bit build's library cannot move a list
}

//	--------------------------------------------------------------------------------
/// A barbarian of the same tribe
bool CvTribeArmyOwner::IsComrade(const CvUnit& kUnit, const CvUnit& kOther) const
{
	return kUnit.isBarbarian() && kUnit.GetBarbarianTribe() == kOther.GetBarbarianTribe();
}

//	--------------------------------------------------------------------------------
bool CvTribeArmyOwner::IsSeaArmy(const CvFieldArmy& kArmy) const
{
	const Tribe* pTribe = FindTribeOf(kArmy);
	return pTribe != NULL && CvBarbarianTribes::IsSeaTribe(*pTribe);
}

//	--------------------------------------------------------------------------------
/// The closest base of the tribe
const CvPlot* CvTribeArmyOwner::GetHome(const CvFieldArmy& kArmy, const CvUnit& kUnit, int* piDistance) const
{
	const Tribe* pTribe = FindTribeOf(kArmy);
	if(pTribe == NULL)
	{
		if(piDistance != NULL)
			*piDistance = MAX_INT;
		return NULL;
	}
	const CvCity* pBase = FindBase(*pTribe, *kUnit.plot(), piDistance);
	return (pBase != NULL) ? pBase->plot() : NULL;
}

//	--------------------------------------------------------------------------------
/// The tribe first deals with the cities that it has just taken
void CvTribeArmyOwner::BeforeOrders(int iArmyID)
{
	CvBarbarianTribes::DoCaptured(iArmyID);
}

//	--------------------------------------------------------------------------------
void CvTribeArmyOwner::MakePlans(int iArmyID)
{
	Tribe* pTribe = FindLedTribe(iArmyID);
	if(pTribe != NULL)
		::MakePlans(*pTribe);
}

//	--------------------------------------------------------------------------------
/// The city has just fallen, so those who can still move go on to the next one
void CvTribeArmyOwner::OnTargetGone(CvFieldArmy& kArmy)
{
	Tribe* pTribe = FindTribeOf(kArmy);
	if(pTribe == NULL)
		return;
	RemoveFallen(pTribe->kCampaign);
	TakeNextCity(*pTribe);
}

//	--------------------------------------------------------------------------------
/// Those who are not on the campaign: the king goes back to his city, and the others guard the base that is the closest to them
bool CvTribeArmyOwner::DoHomeStep(const CvFieldArmy& kArmy, CvUnit* pUnit)
{
	const Tribe* pTribe = FindTribeOf(kArmy);
	if(pTribe == NULL)
		return false;
	const Tribe& kTribe = *pTribe;
	const bool bKing = pUnit->GetID() == kTribe.iUnitID;
	const std::vector<CvCity*> vpBases = CvBarbarianTribes::GetBases(kTribe);
	if(vpBases.empty())
		return false;
	return bKing ? StepKingHome(pUnit, *vpBases[0]) : StepGuard(kTribe, pUnit, *FindBase(kTribe, *pUnit->plot()));
}

//	--------------------------------------------------------------------------------
/// The numbers of the tribes
const CvArmyRules& CvTribeArmyOwner::GetRules()
{
	m_kRules.iMeetingDistance = GC.getBARBARIAN_TRIBE_MEETING_DISTANCE();
	m_kRules.iMeetingTurns = GC.getBARBARIAN_TRIBE_MEETING_TURNS();
	m_kRules.iInvadeMinUnits = GC.getBARBARIAN_INVASION_MIN_UNITS();
	m_kRules.iRaidMinUnits = GC.getBARBARIAN_RAID_MIN_UNITS();
	m_kRules.iSiegeTurns = GC.getBARBARIAN_INVASION_SIEGE_TURNS();
	m_kRules.iDefenseRange = GC.getBARBARIAN_RAID_DEFENSE_RANGE();
	// The troops may stand on the other side of their base
	m_kRules.iMaxRange = max(GC.getBARBARIAN_INVASION_RANGE(), GC.getBARBARIAN_INVASION_FAR_RANGE()) + 2 * GC.getBARBARIAN_TRIBE_GUARD_RANGE();
	m_kRules.iRetreatPercent = GC.getBARBARIAN_TRIBE_RETREAT_PERCENT();
	m_kRules.iReturnPercent = GC.getBARBARIAN_TRIBE_RETURN_PERCENT();
	m_kRules.iLeaderRetreatPercent = GC.getBARBARIAN_KING_RETREAT_PERCENT();
	m_kRules.iLeaderReturnPercent = GC.getBARBARIAN_KING_HEALTH_PERCENT();
	// They storm a city if their blows add up to this share of what is left of it, because some of them do less than expected
	m_kRules.iAssaultSurplus = 110;
	// Nobody but the king risks his last third against a unit
	m_kRules.iStrikeMinPercent = 33;
	m_kRules.bSeesAll = true;
	m_kRules.bGoesAnywhere = true;
	return m_kRules;
}

//	--------------------------------------------------------------------------------
void CvBarbarianTribeAI::Reset()
{
	FieldArmy::Reset(s_kOwner.GetTurn());
}

//	--------------------------------------------------------------------------------
/// Those who have not moved dig in, and nobody acts again in this turn
void CvTribeArmyOwner::EndTurn()
{
	int iLoop = 0;
	CvPlayerAI& kBarbarians = GET_PLAYER(BARBARIAN_PLAYER);
	for(CvUnit* pUnit = kBarbarians.firstUnit(&iLoop); pUnit != NULL; pUnit = kBarbarians.nextUnit(&iLoop))
	{
		if(pUnit->TurnProcessed() || pUnit->isDelayedDeath() || !CvBarbarianTribes::IsCommanded(pUnit))
			continue;
		if(!pUnit->hasMoved() && pUnit->canFortify(pUnit->plot()))
		{
			pUnit->PushMission(CvTypes::getMISSION_FORTIFY());
			pUnit->SetFortifiedThisTurn(true);
		}
		pUnit->finishMoves();
		pUnit->SetTurnProcessed(true);
	}
}

//	--------------------------------------------------------------------------------
/// A tribe whose king can still give orders, or NULL
static Tribe* FindLedTribe(int iKing)
{
	Tribe* pTribe = CvBarbarianTribes::FindTribe(iKing);
	return (pTribe != NULL && FindUnit(pTribe->iUnitID) != NULL && !CvBarbarianTribes::GetBases(*pTribe).empty()) ? pTribe : NULL;
}

//	--------------------------------------------------------------------------------
/// All tribes make their plans and act. While a fight is on screen this returns early, and has to be called again
void CvBarbarianTribeAI::DoTurn()
{
	if(!CvBarbarianTribes::GetTribes().empty())
		FieldArmy::DoTurn(s_kOwner);
}
