#include "CvGameCoreDLLPCH.h"
#include "CvUnitShares.h"
#include "CvPlayer.h"
#include "CvCity.h"
#include "CvUnit.h"
#include "CvUnitClasses.h"
#include "CvUnitProductionAI.h"
#include <algorithm>

// include after all other headers
#include "LintFree.h"

using namespace CvUnitShareRule;

namespace
{
std::vector<Group> s_aGroups;		// in the order of the table
std::vector<int> s_aiGroupOf;		// by UnitTypes
std::vector<int> s_aiUniqueBonus;	// by DomainTypes
int s_iRange = 1, s_iFloor = 0;		// AI_UNIT_SHARE_RANGE_PERCENT, and AI_UNIT_SHARE_FLOOR_PERCENT as a factor

void Complain(const char* szTable, Database::Results& kRow, const char* szWhy)
{
	CUSTOMLOG("%s: %s, %s: %s", szTable, kRow.GetText(0), kRow.GetText(1), szWhy);
}

int GetPercent(const char* szDefine, int iMin)
{
	const int iValue = GC.getDefineINT(szDefine, false);
	const int iUsed = std::min(100, std::max(iMin, iValue));
	if(iUsed != iValue)
		CUSTOMLOG("Defines: %s is %d, but must be from %d to 100: %d is used", szDefine, iValue, iMin, iUsed);
	return iUsed;
}

void CountUnit(UnitTypes eUnit, Count& kCount)
{
	const CvUnitEntry* pkUnit = GC.getUnitInfo(eUnit);
	if(pkUnit == NULL || pkUnit->GetDomainType() == NO_DOMAIN || (pkUnit->GetCombat() <= 0 && pkUnit->GetRangedCombat() <= 0))
		return;
	kCount.aiDomain[pkUnit->GetDomainType()]++;
	if(s_aiGroupOf[eUnit] >= 0)
		kCount.aiGroup[s_aiGroupOf[eUnit]]++;
}

// What the player has and trains, without the orders of one city
Count CountUnits(const CvPlayer& kPlayer, const CvCity* pWithout)
{
	Count kCount;
	kCount.aiGroup.resize(s_aGroups.size(), 0);
	kCount.aiDomain.resize(NUM_DOMAIN_TYPES, 0);
	int iLoop;
	for(const CvUnit* pUnit = kPlayer.firstUnit(&iLoop); pUnit != NULL; pUnit = kPlayer.nextUnit(&iLoop))
	{
		if(!pUnit->isDelayedDeath())
			CountUnit(pUnit->getUnitType(), kCount);
	}
	for(const CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
	{
		if(pCity == pWithout)
			continue;
		for(const OrderData* pOrder = pCity->headOrderQueueNode(); pOrder != NULL; pOrder = pCity->nextOrderQueueNode(pOrder))
		{
			if(pOrder->eOrderType == ORDER_TRAIN)
				CountUnit((UnitTypes)pOrder->iData1, kCount);
		}
	}
	return kCount;
}
}

//	--------------------------------------------------------------------------------
void CvUnitShares::LoadTables()
{
	s_iRange = GetPercent("AI_UNIT_SHARE_RANGE_PERCENT", 1);
	s_iFloor = GetPercent("AI_UNIT_SHARE_FLOOR_PERCENT", 0) * ONE / 100;

	s_aGroups.clear();
	Database::Results kGroups;
	if(GC.GetGameDatabase()->Execute(kGroups,
		"select g.GroupType, g.Domain, ifnull(d.ID, -1), ifnull(g.Weight, -1), ifnull(g.HardMaxPercent, -1) "
		"from AI_UnitShareGroups g left join Domains d on d.Type = g.Domain order by g.rowid"))
	{
		while(kGroups.Step())
		{
			Group g = {kGroups.GetInt(2), kGroups.GetInt(3), kGroups.GetInt(4)};
			if(g.iDomain < 0)
				Complain("AI_UnitShareGroups", kGroups, "unknown Domain, the row does nothing");
			if(g.iWeight < -1 || g.iWeight > MAX_WEIGHT)
			{
				Complain("AI_UnitShareGroups", kGroups, "no weight: Weight must be from 0 to 10000");
				g.iWeight = -1;
			}
			if(g.iHardMax < -1 || g.iHardMax > 100)
			{
				Complain("AI_UnitShareGroups", kGroups, "no hard maximum: HardMaxPercent must be from 0 to 100");
				g.iHardMax = -1;
			}
			s_aGroups.push_back(g);
		}
	}

	s_aiUniqueBonus.assign(NUM_DOMAIN_TYPES, 0);
	Database::Results kDomains;
	if(GC.GetGameDatabase()->Execute(kDomains,
		"select s.Domain, s.UniqueBonus, ifnull(d.ID, -1) from AI_UnitShareDomains s left join Domains d on d.Type = s.Domain order by s.rowid"))
	{
		while(kDomains.Step())
		{
			const int iBonus = kDomains.GetInt(1), iDomain = kDomains.GetInt(2);
			if(iDomain < 0)
				Complain("AI_UnitShareDomains", kDomains, "unknown Domain, the row does nothing");
			else if(iBonus < 0 || iBonus > MAX_WEIGHT)
				Complain("AI_UnitShareDomains", kDomains, "no bonus: UniqueBonus must be from 0 to 10000");
			else
				s_aiUniqueBonus[iDomain] = iBonus;
		}
	}

	Database::Results kWrong;
	if(GC.GetGameDatabase()->Execute(kWrong,
		"select p.GroupType, p.PromotionType, g.GroupType is null from AI_UnitShareGroup_Promotions p left join AI_UnitShareGroups g on g.GroupType = p.GroupType "
		"where g.GroupType is null or p.PromotionType not in (select Type from UnitPromotions) order by p.rowid"))
	{
		while(kWrong.Step())
			Complain("AI_UnitShareGroup_Promotions", kWrong, kWrong.GetBool(2) ? "unknown GroupType, the row does nothing" : "unknown PromotionType, the row does nothing");
	}

	// The first row of the table that fits a unit comes last here, and stays
	s_aiGroupOf.assign(GC.getNumUnitInfos(), -1);
	Database::Results kUnits;
	if(GC.GetGameDatabase()->Execute(kUnits,
		"select u.ID, (select count(*) from AI_UnitShareGroups b where b.rowid < g.rowid) from AI_UnitShareGroups g "
		"join AI_UnitShareGroup_Promotions p on p.GroupType = g.GroupType join Unit_FreePromotions f on f.PromotionType = p.PromotionType "
		"join Units u on u.Type = f.UnitType and u.Domain = g.Domain where u.Combat > 0 or u.RangedCombat > 0 order by g.rowid desc"))
	{
		while(kUnits.Step())
			s_aiGroupOf[kUnits.GetInt(0)] = kUnits.GetInt(1);
	}
}

int CvUnitShares::GetGroup(const CvPlayer& kPlayer, UnitTypes eUnit)
{
	return s_aGroups.empty() || eUnit == NO_UNIT || kPlayer.isHuman() || !kPlayer.isMajorCiv() ? -1 : s_aiGroupOf[eUnit];
}

bool CvUnitShares::IsUnique(const CvPlayer& kPlayer, UnitTypes eUnit)
{
	const CvUnitEntry* pkUnit = GC.getUnitInfo(eUnit);
	const CvUnitClassInfo* pkClass = pkUnit == NULL ? NULL : GC.getUnitClassInfo((UnitClassTypes)pkUnit->GetUnitClassType());
	return pkClass != NULL && pkClass->getDefaultUnitIndex() != eUnit && kPlayer.getCivilizationInfo().getCivilizationUnits(pkUnit->GetUnitClassType()) == eUnit;
}

bool CvUnitShares::IsFull(const CvPlayer& kPlayer, UnitTypes eUnit)
{
	const int iGroup = GetGroup(kPlayer, eUnit);
	return iGroup >= 0 && s_aGroups[iGroup].iHardMax >= 0 && CvUnitShareRule::IsFull(s_aGroups, iGroup, CountUnits(kPlayer, NULL));
}

void CvUnitShares::Reweight(const CvCity& kCity, std::vector<Candidate>& aCandidates)
{
	if(!aCandidates.empty())
		CvUnitShareRule::Reweight(s_aGroups, s_aiUniqueBonus, CountUnits(GET_PLAYER(kCity.getOwner()), &kCity), s_iRange, s_iFloor, aCandidates);
}

Candidate CvUnitShares::GetCandidate(const CvPlayer& kPlayer, UnitTypes eUnit, int iScore, bool bAsked)
{
	const Candidate c = {GetGroup(kPlayer, eUnit), bAsked, iScore, IsUnique(kPlayer, eUnit), GC.getUnitInfo(eUnit)->GetPower()};
	return c;
}

bool CvUnitShares::IsUsed(const CvPlayer& kPlayer, DomainTypes eDomain)
{
	if(!SP_SMART_WAR_AI_ON || kPlayer.isHuman() || !kPlayer.isMajorCiv())
		return false;
	for(size_t i = 0; i < s_aGroups.size(); ++i)
	{
		if(s_aGroups[i].iDomain == eDomain && s_aGroups[i].iWeight >= 0)
			return true;
	}
	return false;
}

bool CvUnitShares::IsHeldBack(const CvCity& kCity, UnitTypes eUnit)
{
	const int iGroup = GetGroup(GET_PLAYER(kCity.getOwner()), eUnit);
	if(iGroup < 0 || s_aGroups[iGroup].iWeight < 0 || !IsUsed(GET_PLAYER(kCity.getOwner()), (DomainTypes)s_aGroups[iGroup].iDomain) ||
		kCity.GetCityStrategyAI()->GetUnitProductionAI()->GetWeight(eUnit) > 0)
		return false;
	for(int i = 0; i < GC.getNumFlavorTypes(); ++i)
	{
		if(GC.getUnitInfo(eUnit)->GetFlavorValue(i) > 0)
			return true;
	}
	return false;	// the mod does not want computers to train it
}

void CvUnitShares::Replace(const CvCity& kCity, std::vector<Candidate>& aCandidates)
{
	CvUnitShareRule::Replace(s_aGroups, s_aiUniqueBonus, CountUnits(GET_PLAYER(kCity.getOwner()), &kCity), aCandidates);
}

UnitTypes CvUnitShares::Choose(const CvCity& kCity, const std::vector<UnitTypes>& aUnits)
{
	const CvPlayer& kPlayer = GET_PLAYER(kCity.getOwner());
	std::vector<Candidate> aCandidates;
	std::vector<UnitTypes> aeGrouped;
	UnitTypes eBest = NO_UNIT;
	int iBest = 0;
	for(size_t i = 0; i < aUnits.size(); ++i)
	{
		const UnitTypes eUnit = aUnits[i];
		const int iScore = kCity.GetCityStrategyAI()->GetUnitProductionAI()->GetWeight(eUnit);
		if(eBest == NO_UNIT || iScore > iBest)
		{
			eBest = eUnit;
			iBest = iScore;
		}
		const Candidate c = GetCandidate(kPlayer, eUnit, iScore);
		if(c.iGroup >= 0 && IsUsed(kPlayer, (DomainTypes)s_aGroups[c.iGroup].iDomain) && (iScore > 0 || IsHeldBack(kCity, eUnit)))
		{
			aCandidates.push_back(c);
			aeGrouped.push_back(eUnit);
		}
	}
	if(aCandidates.empty())
		return eBest;
	const int iFound = FindMostMissing(s_aGroups, s_aiUniqueBonus, CountUnits(kPlayer, NULL), aCandidates);
	return iFound < 0 ? eBest : aeGrouped[iFound];
}
