#pragma once
#ifndef CIV5_FIELD_ARMY_H
#define CIV5_FIELD_ARMY_H

// An army that moves as one body: it meets out of range of a city, marches together, shoots first and storms in one turn.
// The body knows nothing of barbarians and nothing of the Smart AI. Whoever owns the army answers the questions of CvArmyOwner

#include "CvPlot.h"
#include "CvTypes.h"
#include <map>
#include <set>

//	--------------------------------------------------------------------------------
/// The plan of one army. Its owner keeps and saves it: for a tribe it is the campaign (CvBarbarianTribes::Campaign is this type).
/// An army has no id of its own and no pointer to its owner: the owner knows its armies by their address
struct CvFieldArmy
{
	enum { LANDING = -1 };			// iCommitUntil tags a civilization's landing. A king keeps his commitment turn

	// What the army is up to. Saves hold these numbers: never renumber
	enum Strategy
	{
		STRATEGY_GATHER,		// its troops gather at home
		STRATEGY_RAID,			// they pillage the land around a city
		STRATEGY_INVADE,		// they take one city of the enemy after the other
	};
	enum Phase
	{
		PHASE_MARCH,			// the troops go to the meeting place and wait there for the others
		PHASE_ATTACK,
	};

	Strategy eStrategy = STRATEGY_GATHER;
	Phase ePhase = PHASE_MARCH;
	PlayerTypes eEnemy = NO_PLAYER;
	int iCityID = -1;				// the city of the enemy that they are after
	int iLandMeeting = -1;			// plot where those on land meet, -1 = none go on land
	int iSeaMeeting = -1;			// plot where the ships meet, -1 = no ships
	int iPhaseTurn = 0;				// turn when the phase began
	int iMarchUntil = 0;			// whoever is not at the meeting place by then is stuck
	int iMeetingTurn = -1;			// turn when half of the troops had come to the meeting place
	int iCommitUntil = 0;			// an invasion is not given up before this turn
	int iStrength = 0;				// of the troops when they left, in hundredths
	int iNextTurn = 0;				// no new campaign before this turn
	std::vector<int> viUnits;		// the troops, without the leader

	bool IsActive() const { return eStrategy != STRATEGY_GATHER; }
	bool HasUnit(int iUnitID) const { return std::find(viUnits.begin(), viUnits.end(), iUnitID) != viUnits.end(); }
};

//	--------------------------------------------------------------------------------
/// The numbers of an owner. The body reads them when a Scope opens and they do not change while it is open
struct CvArmyRules
{
	int iMeetingDistance;		// tiles from the city where the army meets
	int iMeetingTurns;			// turns it waits there for the last ones (before the game speed is applied)
	int iInvadeMinUnits;		// so many at the meeting place are enough to go on to a siege
	int iRaidMinUnits;			// and so many for a raid
	int iSiegeTurns;			// the estimate looks this many turns ahead; a siege that takes longer counts as "never"
	int iDefenseRange;			// defenders and loot this near to a city belong to it
	int iMaxRange;				// the longest way that is measured, in tiles
	int iRetreatPercent;		// below this health a unit leaves the front
	int iReturnPercent;			// from this health it comes back
	int iLeaderRetreatPercent;	// the same for the leader
	int iLeaderReturnPercent;
	int iAssaultSurplus;		// they storm when their blows are this percent of the hit points the city has left
	int iStrikeMinPercent;		// who is not the leader strikes at units only above this health
	bool bSeesAll;				// every enemy unit counts, seen or not: SeesUnit is not asked
	bool bGoesAnywhere;			// every plot is known and no border is closed: CanPass and KnowsPlot are not asked
	bool bCoastalSupport = false;	// check each supporting ship's way to a coastal siege
	bool bNavalInvasion = false;	// allow escorted landings and fleets
};

struct CvArmyTurn;				// further down: how far an owner's armies have come in this turn

// What an owner says when his army is about to strike at its city
enum ArmyStormAnswer
{
	ARMY_STORM,					// strike, and take the city if it falls
	ARMY_SHOOT_ON,				// keep it down, do not enter: nobody strikes in this turn, and those who shoot go on
	ARMY_LEAVE,					// the owner gives the siege up; in this turn the same as ARMY_SHOOT_ON
};

//	--------------------------------------------------------------------------------
/// What the body asks whoever owns the army
class CvArmyOwner
{
public:
	virtual ~CvArmyOwner() {}

	// Who. Asked once when a Scope opens
	virtual PlayerTypes GetPlayer() const = 0;
	virtual const CvArmyRules& GetRules() = 0;
	virtual CvArmyTurn& GetTurn() = 0;		// always the same one: the body keeps in it what must outlast a fight on screen

	// Armies and units
	/// The ids of the armies that act in this turn, in this order. Asked when the turn begins; the list is empty then
	virtual void GetArmies(std::vector<int>& viArmies) const = 0;
	/// The plan of the army with this id, or NULL. With bMustLead only an army that may begin a new stage of its turn
	virtual CvFieldArmy* FindArmy(int iArmyID, bool bMustLead) = 0;
	virtual const CvFieldArmy* FindArmyOf(const CvUnit& kUnit) const = 0;	// the plan of the army that this unit follows, or NULL
	virtual int GetLeader(const CvFieldArmy& kArmy) const = 0;				// unit id, -1 = none. Asked often: it must be cheap
	/// The units that take orders in this army's turn: its troops, its leader, and those of the same group who stay at home.
	/// Only living combat units that FindUnit finds, in the owner's unit order
	virtual void GetMembers(const CvFieldArmy& kArmy, std::vector<int>& viMembers) const = 0;
	virtual bool IsComrade(const CvUnit& kUnit, const CvUnit& kOther) const = 0;	// may the first protect the second, a siege weapon?
	virtual bool IsSeaArmy(const CvFieldArmy& kArmy) const = 0;				// it travels on ships only
	/// The plot where a unit that is not on the campaign belongs, or NULL, and optionally how far away that is
	virtual const CvPlot* GetHome(const CvFieldArmy& kArmy, const CvUnit& kUnit, int* piDistance) const = 0;

	// What it knows. An army counts, avoids and goes for nothing that its owner could not know of
	virtual bool SeesUnit(const CvUnit& kUnit) const = 0;					// may the army count this enemy unit? Not asked with bSeesAll
	virtual bool KnowsCity(const CvCity& kCity) const = 0;					// has the owner seen this enemy city?
	virtual bool KnowsPlot(const CvPlot& kPlot) const = 0;					// has it seen this plot? Not asked with bGoesAnywhere
	virtual bool CanPass(const CvUnit& kUnit, const CvPlot& kPlot) const = 0;	// may a way lead over this plot? Not asked with bGoesAnywhere
	virtual int GetKnownDamage(const CvCity& kCity) const = 0;				// the city's damage as far as the owner knows
	/// Strength to add for the defenders of a city that the owner cannot see but has to expect, in hundredths
	virtual int GetHiddenDefense(const CvCity& kCity, int iSeenDefenders) const = 0;

	// The turn
	virtual void BeforeOrders(int iArmyID) = 0;								// before its plans and each step of each unit. The army may be gone afterwards
	virtual void MakePlans(int iArmyID) = 0;								// once per turn, before anybody of the army acts. The army may end here
	/// The strategy is to invade and the target is no longer a city of the enemy: a new target, or the end of the campaign
	virtual void OnTargetGone(CvFieldArmy& kArmy) = 0;
	/// One order for a member that is not on the campaign. True = an order was given, ask again
	virtual bool DoHomeStep(const CvFieldArmy& kArmy, CvUnit* pUnit) = 0;
	/// All armies have acted. This can come more than once in a turn, so the second time it must do no harm
	virtual void EndTurn() = 0;

	// Whose eyes and whose wars count for the army. Asked once when a Scope opens. It is the team of GetPlayer() at that moment, unless
	// the owner says otherwise: the tribes name the barbarians' team, as their code always did
	virtual TeamTypes GetTeam() const;

	// Judgement
	/// The army is about to strike at its city, and iFirstIn is the id of one of those who would. Whoever strikes may take the city: does the
	/// owner want that now? Asked once for an army in a turn, before its first blow, and the answer counts for all of that turn. The body holds
	/// its plan while it asks: the answer must not move a unit, and must not start or end an army. Who does not answer storms
	virtual ArmyStormAnswer MayStorm(const CvFieldArmy& kArmy, const CvCity& kCity, int iFirstIn);
};

namespace FieldArmy
{
/// Says for whom the army code works, from here to the end of the block. Every way into the body opens one.
/// Scopes nest: the inner one counts, and the outer one is back when it closes.
/// Player, team and rules are read when it opens and stay as they are until it closes: an army has the same rules for all of a turn.
/// A script that changes a define and reloads the defines in the middle of a turn is not supported
class Scope
{
public:
	explicit Scope(CvArmyOwner& kOwner);
	~Scope();

private:
	Scope(const Scope&);				// not to be copied
	Scope& operator=(const Scope&);

	CvArmyOwner* m_pBefore;				// what counted before this one
	PlayerTypes m_eBeforePlayer;
	TeamTypes m_eBeforeTeam;
	const CvArmyRules* m_pBeforeRules;
	CvArmyTurn* m_pBeforeTurn;
};
CvArmyOwner& Owner();					// all five need an open Scope; without one they assert and must not be called
PlayerTypes Player();
TeamTypes Team();
const CvArmyRules& Rules();
CvArmyTurn& Turn();

// Who can go on a campaign: troops on land, ships, or both
enum
{
	GO_BY_LAND = 1,
	GO_BY_SEA = 2,
};

// How they attack a city in this turn
enum Assault
{
	ASSAULT_WAIT,
	ASSAULT_CAREFUL,		// those strike who survive it well
	ASSAULT_ALL,			// the city falls if everyone strikes
};

// What it costs to enter a plot, in half moves
enum
{
	COST_ROAD = 1,
	COST_FLAT = 2,
	COST_ROUGH = 4,
	COST_IN_THE_WAY = 4,	// on top of that where an enemy stands, because they have to beat him
	COST_UNDER_FIRE = 4,	// and within range of an enemy city
	COST_EMBARK = 4,		// between land and water, because that ends the turn
};

// The way from every plot to the closest of some places for those on land [0] and for ships [1], in half moves, or -1 = there is none.
// Empty = the army has nobody to go that way
struct Ways
{
	std::vector<int> aviCosts[2];
};

// A siege that never succeeds takes so many turns
static const int NEVER = 1000;

// Places where the leader could die in the next turn are worse for him than any way, and than to be without his troops
static const int COST_DEADLY = 5000;

// What it costs a siege weapon to stand with enemies near and nobody beside it
static const int COST_ALONE = 100;

//	--------------------------------------------------------------------------------
// Where a unit can get to in this turn. To ask the pathfinder for every plot would be slow, because it searches the whole land if there is
// no way. Troops on land only go on board if they have to cross the sea
class Reach
{
public:
	explicit Reach(const CvUnit& kUnit, bool bCross = false);

	const std::vector<int>& GetPlots() const { return m_viPlots; }									// where it can stay, its own place included
	bool HasMovesLeft(const CvPlot& kPlot) const { return m_viMoves[kPlot.GetPlotIndex()] > 0; }	// after it got there
	int GetPlacesBeside(const CvPlot& kPlot, bool bIfRoom = false) const;
	const CvPlot* FirstStep(const CvPlot& kGoal) const;
	bool CanAttack(const CvPlot& kPlot) const { return GetPlacesBeside(kPlot) != 0; }

private:
	std::vector<int> m_viMoves;
	std::vector<int> m_viFirst;		// first visible step toward each stop, for a civilization
	std::vector<bool> m_vbStay;
	std::vector<int> m_viPlots;
};

//	--------------------------------------------------------------------------------
// One of those who take part in the siege of a city. The places beside it go by their direction, and sets of them are bit masks
struct Besieger
{
	int iUnitID;
	int iDamage;			// hit points that the city loses if he attacks it from beside it, with a blow or a shot
	int iBlow;				// with a blow
	int iHealth;			// in percent
	int iPlace;				// where he stands beside the city, or -1
	int iNow;				// the places from where he can strike a blow in this turn
	int iNowIfRoom;			// or could if somebody made room for him
	int iLater;				// the places for such a unit
	bool bLeader;
	bool bCanLeave;			// he could make room for somebody else
	bool bCareful;			// he survives a blow well

	int iRate;				// those with the highest get the first places
	int iCan;				// the places that he can get
	int iGoal;				// the one that he gets

	bool operator<(const Besieger& kOther) const { return (iRate != kOther.iRate) ? iRate > kOther.iRate : iUnitID < kOther.iUnitID; }
};
typedef std::vector<Besieger> Besiegers;

// For how many more there is room on each place beside a city
struct Room
{
	int aiFree[NUM_DIRECTION_TYPES];
	int aiIfLeft[NUM_DIRECTION_TYPES];	// if all those leave who can
};

// The plan for the siege of a city in this turn
struct Siege
{
	Assault eAssault;
	std::vector<std::pair<int, int> > vStormers;	// those who get a place beside the city, with its plot, and strike if there is an assault
	std::vector<int> viLeavers;						// those who have to make room for them
	bool bBlocked;									// somebody gets no place because enemies stand there

	Siege() : eAssault(ASSAULT_WAIT), bBlocked(false) {}
	bool IsLeaver(const CvUnit& kUnit) const { return std::find(viLeavers.begin(), viLeavers.end(), kUnit.GetID()) != viLeavers.end(); }
	bool IsStormer(const CvUnit& kUnit) const { return GetPlace(kUnit) != NULL; }
	const CvPlot* GetPlace(const CvUnit& kUnit) const
	{
		for(size_t i = 0; i < vStormers.size(); i++)
		{
			if(vStormers[i].first == kUnit.GetID())
				return GC.getMap().plotByIndex(vStormers[i].second);
		}
		return NULL;
	}
};

// The armies act one after the other, and each of them in these stages
enum Stage
{
	STAGE_PLANS,			// no orders yet
	STAGE_BACK,				// the badly wounded make room for others
	STAGE_RUSH,				// if blows are enough to take the city, they fall before anybody who moves up for a shot is in the way
	STAGE_SHOOT,
	STAGE_STORM,
	STAGE_FOLLOW,
	STAGE_HOME,				// those who are not on the campaign
	NUM_STAGES,
};

//	--------------------------------------------------------------------------------
int ScaledTurns(int iTurns);
bool IsShip(const CvUnit& kUnit);
bool IsSiegeWeapon(const CvUnit& kUnit);
int GetDistance(const CvPlot& kPlot, const CvPlot& kOther);
int DistanceTo(const CvUnit& kUnit, const CvPlot& kPlot);
CvUnit* FindUnit(int iUnitID);
CvCity* GetTarget(const CvFieldArmy& kArmy);
int HealthOf(const CvUnit& kUnit);
int StrengthOf(const CvUnit& kUnit);
int SumStrength(const CvPlot& kPlace, int iMin, int iMax, bool bEnemies);
int CountLootFor(const std::vector<int>& viUnits, const CvCity& kCity);
int GetProtectionCost(const CvUnit& kWeapon, const CvPlot& kPlot);
bool IsInDanger(const CvUnit& kUnit, const CvPlot& kPlot);
bool MustCross(const CvUnit& kUnit, const CvPlot& kGoal);
int GetRouteFlags(const CvUnit& kUnit, const CvPlot& kGoal);
bool GoTo(CvUnit* pUnit, const CvPlot& kGoal);
bool HasRoom(const CvPlot& kPlot, const CvUnit& kUnit);
int GetMaxCost(int iRange);
int GetMaxCost();
const std::vector<int>& GetWay(const CvUnit& kUnit, const CvPlot& kGoal);
void MeasureWays(const std::vector<int>& viPlaces, const std::vector<int>& viUnits, Ways& kWays, bool bCross = false);
void MeasureWaysOfArmy(const CvFieldArmy& kArmy, Ways& kWays, bool bCross = false);
bool IsAshore(const CvUnit& kUnit, const CvPlot& kPlot, const CvPlot& kGoal);
int EstimateSiege(const CvFieldArmy& kArmy, const std::vector<int>& viUnits, CvCity& kCity, const Ways& kWays, int iMarchTurns = 0);
std::vector<int> GetBesiegers(const CvFieldArmy& kArmy, const CvPlot& kCity);
int GetWaysTo(const CvFieldArmy& kArmy, const CvCity& kCity, const Ways& kWays);
int GetMarchTurns(const CvFieldArmy& kArmy, const CvCity& kCity, const Ways& kWays);
bool IsOverseas(const CvFieldArmy& kArmy, const CvCity& kCity);
void MarchTo(CvFieldArmy& kArmy, const CvCity& kCity, const Ways& kWays);
bool HasGathered(CvFieldArmy& kArmy);
void SetPhase(CvFieldArmy& kArmy, CvFieldArmy::Phase ePhase);
void RemoveFallen(CvFieldArmy& kArmy);
bool Strike(CvUnit* pUnit, const Reach& kReach, const CvPlot& kPlace, int iRange, bool bCatch, bool bKill = false);
bool WouldGo(const CvUnit& kUnit, const CvPlot& kPlot);
bool ShootAtUnits(CvUnit* pWeapon);
bool DoTurn(CvArmyOwner& kOwner);
void Reset(CvArmyTurn& kTurn);
void ForgetWays(CvArmyTurn& kTurn);

//	--------------------------------------------------------------------------------
/// Send a unit to the best place that it can get to in this turn. Of two places the one with the lower rate is better, and MAX_INT means
/// not there. What takes long to find out about a place is not in its rate but in kExtra, which comes on top of it: only places that could be
/// the best are asked for that. False = it is where it was, because there is none better
template<class Rate, class Extra> bool GoToBest(CvUnit* pUnit, const Reach& kReach, const Rate& kRate, const Extra& kExtra)
{
	const int iUnitID = pUnit->GetID();
	const CvPlot* pHere = pUnit->plot();
	int iRateHere = kRate(*pHere);
	if(iRateHere != MAX_INT)
		iRateHere += kExtra(*pHere);
	std::set<std::pair<std::pair<int, int>, bool> > sGoals;		// rate and plot, and whether that is all
	for(size_t i = 0; i < kReach.GetPlots().size(); i++)
	{
		const CvPlot& kPlot = *GC.getMap().plotByIndex(kReach.GetPlots()[i]);
		const int iRate = (&kPlot != pHere) ? kRate(kPlot) : iRateHere;
		if(iRate < iRateHere)
			sGoals.insert(std::make_pair(std::make_pair(iRate, kPlot.GetPlotIndex()), false));
	}
	for(int iTries = 0; iTries < 3 && !sGoals.empty();)
	{
		const std::pair<int, int> kGoal = sGoals.begin()->first;
		const bool bAll = sGoals.begin()->second;
		const CvPlot& kPlot = *GC.getMap().plotByIndex(kGoal.second);
		sGoals.erase(sGoals.begin());
		if(!bAll)
		{
			const int iRate = kGoal.first + kExtra(kPlot);
			if(iRate < iRateHere)
				sGoals.insert(std::make_pair(std::make_pair(iRate, kGoal.second), true));
			continue;
		}
		iTries++;
		if(!Rules().bGoesAnywhere)
		{
			// Only one choice goes to the engine. Even a refusal can have run a script.
			const CvPlot* pStep = kReach.FirstStep(kPlot);
			if(pStep == NULL)
				return false;
			return GoTo(pUnit, *pStep);
		}
		if(!GoTo(pUnit, kPlot))
			continue;
		pUnit = FindUnit(iUnitID);
		return pUnit == NULL || pUnit->plot() != pHere;
	}
	return false;
}

//	--------------------------------------------------------------------------------
template<class Rate> bool GoToBest(CvUnit* pUnit, const Reach& kReach, const Rate& kRate)
{
	return GoToBest(pUnit, kReach, kRate, [](const CvPlot&) -> int { return 0; });
}

//	--------------------------------------------------------------------------------
/// The way is full, so a unit changes places with one of the next plot that wants to go the other way, or does not mind. Rates as in GoToBest
template<class Rate> bool ChangePlaces(CvUnit* pUnit, const Rate& kRate)
{
	// The first leg bypasses stacking and can run a script. A civilization cannot promise
	// the second order or borrow a blocker from another command.
	if(!Rules().bGoesAnywhere)
		return false;
	const CvPlot& kHere = *pUnit->plot();
	CvUnit* pBest = NULL;
	int iBestRate = kRate(kHere);
	if(iBestRate <= 1)
		return false;												// it is where it wants to be, more or less
	for(int iDirection = 0; iDirection < NUM_DIRECTION_TYPES; iDirection++)
	{
		const CvPlot* pPlot = plotDirection(kHere.getX(), kHere.getY(), (DirectionTypes)iDirection);
		if(pPlot == NULL || pPlot->isCity() || pPlot->isMountain() || HasRoom(*pPlot, *pUnit) || kRate(*pPlot) >= iBestRate || !pUnit->canMoveInto(*pPlot, CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE))
			continue;
		for(int i = 0; i < pPlot->getNumUnits(); i++)
		{
			CvUnit* pOther = pPlot->getUnitByIndex(i);
			if(pOther == NULL || pOther->getOwner() != Player() || pOther->isDelayedDeath() || !pOther->canMove() || !pOther->AreUnitsOfSameType(*pUnit)
			    || !pOther->canMoveInto(kHere, CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE) || !WouldGo(*pOther, kHere))
				continue;
			pBest = pOther;
			iBestRate = kRate(*pPlot);
			break;
		}
	}
	if(pBest == NULL)
		return false;
	const CvPlot& kThere = *pBest->plot();
	pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), kThere.getX(), kThere.getY(), GetRouteFlags(*pUnit, kThere) | MOVE_IGNORE_STACKING);
	return pUnit->atPlot(kThere) && GoTo(pBest, kHere);
}

//	--------------------------------------------------------------------------------
/// Like GoToBest, but if there is no better place with room for one more, somebody else may leave his
template<class Rate> bool GoOrChange(CvUnit* pUnit, const Reach& kReach, const Rate& kRate)
{
	return GoToBest(pUnit, kReach, kRate) || (pUnit->canMove() && !pUnit->isInCombat() && ChangePlaces(pUnit, kRate));
}

//	--------------------------------------------------------------------------------
/// The same for a leader or a siege weapon, who avoid places where their enemies could kill them in their next turn
template<class Rate> bool GoOrChangeSafely(CvUnit* pUnit, const Reach& kReach, const Rate& kRate)
{
	const auto kDanger = [&](const CvPlot& kPlot) -> int { return IsInDanger(*pUnit, kPlot) ? COST_DEADLY : 0; };
	if(GoToBest(pUnit, kReach, kRate, kDanger))
		return true;
	return pUnit->canMove() && !pUnit->isInCombat() && ChangePlaces(pUnit, [&](const CvPlot& kPlot) -> int
	{
		const int iRate = kRate(kPlot);
		return (iRate == MAX_INT) ? MAX_INT : iRate + kDanger(kPlot);
	});
}
}

//	--------------------------------------------------------------------------------
/// What the armies of one owner have found out and how far they have come. A fight on screen interrupts them, and the next update carries on
/// from here. The order in which they act is the same for all players of a game, whoever watches. Never saved; only the body reads it
struct CvArmyTurn
{
	// Since the army that acts now began its plans. Thrown away when the last army has acted (FieldArmy::ForgetWays)
	std::vector<bool> vbUnderFire;									// plots within range of an enemy city
	std::map<std::pair<int, std::vector<int> >, std::vector<int> > mWays;	// goal and movement rules

	int iTurn = -1;
	std::vector<int> viArmies;										// the armies that were there when the turn began
	size_t iArmy = 0;
	int iStage = FieldArmy::STAGE_PLANS;
	std::vector<int> viUnits;										// who acts in this stage, in this order
	size_t iUnit = 0;
	int iStep = 0;
	std::set<int> sStopped;			// an order failed this turn; its refusal is not a scouting report
	bool bSiege = false;
	FieldArmy::Siege kSiege;
	int iStormAnswer = -1;											// what MayStorm said for the army that acts now; -1 = not asked in this turn
};

#endif
