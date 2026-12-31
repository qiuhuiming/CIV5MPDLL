#pragma once
#ifndef CIV5_CIV_ARMIES_H
#define CIV5_CIV_ARMIES_H

#include "CvFieldArmy.h"

//	--------------------------------------------------------------------------------
/// One field army of a civilization, with what its mind remembers about it
struct CvCivArmy
{
	enum Goal { GOAL_KING_CITY, GOAL_CITY, GOAL_RAID };		// 0, 1, 2 in saves
	enum EndReason { END_NONE, END_TAKEN, END_TARGET_GONE, END_PEACE, END_LOSSES, END_STALLED, END_HOME, END_NO_WAY, END_HOLD, END_TEST };

	/// Two ships cover a full landing. One suffices for a smaller detachment or to finish a crossing
	static int EscortsNeeded(int iSoldiers) { return iSoldiers >= 6 ? 2 : 1; }

	int iID = 0;					// counts up from 1 for each player, never used twice in a game
	CvFieldArmy kPlan;				// what the body works on
	Goal eGoal = GOAL_CITY;
	int iStartTurn = -1;
	int iStartUnits = 0;
	int iStartStrength = 0;			// FieldArmy::StrengthOf of all units when it set out
	int iLost = 0;					// units that fell since then
	int iHomeCityID = -1;			// where it set out and where it goes when it ends; -1 = that city is gone
	int iLastGainTurn = -1;			// the last turn in which the target lost hit points or the phase went on
	int iLastTargetDamage = 0;		// the target's damage as far as the owner knew it at the end of its last turn
	int iTargetPlot = -1;			// where the target is: once it is taken, its id is another one
	int iHoldTurns = 0;				// consecutive turns in which the army was told to stay out
	int iLastHoldTurn = -1;			// game turn of the last refusal
	int iLastHomeAlarm = -1;		// a quiet review clears the alarm
	int iBestTargetDamage = 0;		// most damage seen since the attack began
	int iWoundedTurn = -1;			// when the wounded were last counted at the meeting place
	std::vector<int> viWounded;		// still in the army, waiting there for one turn
	EndReason eEnded = END_NONE;	// set = no orders any more; the record goes at the end of the turn
};

//	--------------------------------------------------------------------------------
/// The field armies of one civilization: its answers to the body, and the calls for its mind
class CvCivArmies : public CvArmyOwner
{
public:
	CvCivArmies();
	void Init(CvPlayer* pPlayer);
	void Reset();
	void Read(FDataStream& kStream);	// the block of 5.3
	void OnUnitsLoaded();			// reconcile the ship setting before anyone counts or commands troops
	void Write(FDataStream& kStream) const;

	/// May this player have field armies at all? The switch is on, it is a major civilization, alive, and no human plays it
	static bool IsActive(const CvPlayer& kPlayer);
	/// Does a field army command this unit? Then nobody else gives it orders, takes it over, disbands it or gives it away.
	/// False at once when the switch is off
	static bool IsCommanded(const CvUnit& kUnit);
	/// Could this unit join a field army of its owner? Alive, a combat unit on land or at sea, not immobile, in no field army, in no army of an
	/// operation, and without an order or a levy of a province. The one test of Start and Reinforce: the mind asks it before it offers a unit
	static bool IsFreeToJoin(const CvUnit& kUnit, bool bOnTheMove = false);

	// For CvPlayerAI::AI_unitUpdate
	bool HasWork() const { return !m_vArmies.empty() || !m_mReturning.empty(); }
	bool DoTurn();						// false = a fight is on screen. Returning troops act even if no siege remains

	// For the mind (CvMilitaryAI from B2b on) and for test scripts. While DoTurn runs, Start and Reinforce return 0 and Estimate says NEVER.
	// Start also gives 0 when SP_ARMY_MAX armies of this player are under way (every goal counts), and for a city that one of them is after
	int Start(CvCivArmy::Goal eGoal, CvFieldArmy::Strategy eStrategy, CvCity& kTarget, const std::vector<int>& viUnits, int iHomeCityID);	// the id, or 0 = not started
	void End(int iArmyID, CvCivArmy::EndReason eWhy);
	/// For sieges only. With the default of 1, take all who can join. Above 1, take the first iMinimum who can join, or none
	int Reinforce(int iArmyID, const std::vector<int>& viUnits, int iMinimum = 1);
	/// Did we withdraw from this city too recently to try it again, even for a raid?
	bool IsRestingTarget(const CvCity& kCity) const;
	void Release(int iUnitID);										// one unit leaves its army (it goes home wounded, or somebody needs it more)
	const std::vector<CvCivArmy>& GetAll() const { return m_vArmies; }
	const CvCivArmy* Find(int iArmyID) const;
	const CvCivArmy* FindOfUnit(int iUnitID) const;
	const CvCivArmy* FindOfTarget(const CvCity& kCity) const;
	int CountRunning() const;										// armies that have not ended: GetAll() also holds those that ended in this turn
	int CountUnits() const;											// all commanded units, including those on the way home
	/// In how many turns would these units take the city, from what this player sees? FieldArmy::NEVER = not in time, or no way.
	/// Opens a Scope. Costs a way search per call: at most SP_ARMY_MAX_ESTIMATES in a turn of one player, then it says NEVER
	/// pbChecked distinguishes a search that found no way from a refused request
	int Estimate(const std::vector<int>& viUnits, CvCity& kTarget, int* piMarchTurns = NULL, bool* pbChecked = NULL);

	/// The mind supplies known cities and their nearest homes. Siege worth or known loot ranks them, with the same ties
	struct Target
	{
		CvCity* pCity;
		int iOwner;
		int iCityID;
		int iHomeCityID;			// nearest home on the same land, otherwise the departure port
		int iDistance;				// from there, in tiles
		int iWorth;
		std::vector<int> viUnits;	// who could go, the nearest first
		int iTurns;					// in which they would take it, -1 = not asked
		int iValue;					// worth and speed together, 0 = they cannot take it

		// The best first. Never by an address: the order has to be the same on every machine
		bool operator<(const Target& kOther) const
		{
			if(iWorth != kOther.iWorth)
				return iWorth > kOther.iWorth;
			if(iDistance != kOther.iDistance)
				return iDistance < kOther.iDistance;
			return (iOwner != kOther.iOwner) ? iOwner < kOther.iOwner : iCityID < kOther.iCityID;
		}
	};
	void ConsiderRaid(std::vector<Target>& vTargets, const std::vector<int>& viRaiders);

	// When a unit gets a new id (an upgrade): the new one takes the place of the old
	void OnUnitReplaced(int iOldID, int iNewID);

	// CvArmyOwner: the answers of 4.5
	virtual PlayerTypes GetPlayer() const;
	virtual const CvArmyRules& GetRules();
	virtual CvArmyTurn& GetTurn();
	virtual void GetArmies(std::vector<int>& viArmies) const;
	virtual CvFieldArmy* FindArmy(int iArmyID, bool bMustLead);
	virtual const CvFieldArmy* FindArmyOf(const CvUnit& kUnit) const;
	virtual int GetLeader(const CvFieldArmy& kArmy) const;
	virtual void GetMembers(const CvFieldArmy& kArmy, std::vector<int>& viMembers) const;
	virtual bool IsComrade(const CvUnit& kUnit, const CvUnit& kOther) const;
	virtual bool IsSeaArmy(const CvFieldArmy& kArmy) const;
	virtual const CvPlot* GetHome(const CvFieldArmy& kArmy, const CvUnit& kUnit, int* piDistance) const;
	virtual bool SeesUnit(const CvUnit& kUnit) const;
	virtual bool KnowsCity(const CvCity& kCity) const;
	virtual bool KnowsPlot(const CvPlot& kPlot) const;
	virtual bool CanPass(const CvUnit& kUnit, const CvPlot& kPlot) const;
	virtual int GetKnownDamage(const CvCity& kCity) const;
	virtual int GetHiddenDefense(const CvCity& kCity, int iSeenDefenders) const;
	virtual void BeforeOrders(int iArmyID);
	virtual void MakePlans(int iArmyID);
	virtual void OnTargetGone(CvFieldArmy& kArmy);
	virtual bool DoHomeStep(const CvFieldArmy& kArmy, CvUnit* pUnit);
	virtual void EndTurn();
	virtual ArmyStormAnswer MayStorm(const CvFieldArmy& kArmy, const CvCity& kCity, int iFirstIn);

private:
	CvCivArmy* FindByPlan(const CvFieldArmy& kArmy);	// by address
	void Rebuild();										// m_viCommanded from the lists
	void EraseEnded();
	void RestTarget(const CvFieldArmy& kPlan);
	bool EndRaidIfDone(const CvCivArmy& kArmy, const CvCity& kCity);
	void SendHome(int iUnitID, int iHomeCityID, bool bEscort = false);
	void SendWoundedHome(CvCivArmy& kArmy);
	bool IsEscorting(const CvUnit& kShip) const;
	bool HasReturnCover(const CvUnit& kUnit, const CvPlot& kStep) const;
	const CvPlot* FindReturnStep(const CvUnit& kUnit, const CvPlot* pHome) const;
	bool ReturnHome();
	CvCity* CheckTarget(CvCivArmy& kArmy);
	void UpgradeUnits(int iArmyID);
	void NoteDamage(CvCivArmy& kArmy, const CvCity& kCity) const;

	CvPlayer* m_pPlayer;
	std::vector<CvCivArmy> m_vArmies;		// in the order they started. A record is erased only in EndTurn and in Start, never while the body runs
	int m_iNextID;
	typedef std::map<std::pair<PlayerTypes, int>, int> RestingTargets;	// enemy and city id to the turn we gave up
	RestingTargets m_mRestingTargets;
	struct Return
	{
		int iHomeCityID = -1;
		int iStartTurn = -1;
		int iLastOrderTurn = -1;
		int iBlockedTurns = 0;
	};
	typedef std::map<int, Return> Returning;	// by unit id
	Returning m_mReturning;
	std::vector<int> m_viCommanded;			// sorted ids of all troops under orders, including those going home. Not saved
	CvArmyRules m_kRules;					// from the defines, whenever a Scope opens. Not saved
	CvArmyTurn m_kTurn;						// not saved
	bool m_bActing;							// DoTurn runs: the body holds plans and ways, so no list may grow or shrink. Not saved
	int m_iOrderingUnit;					// callbacks can put the current actor on the return list. Not saved
	int m_iEstimates;						// in this turn. Not saved
	int m_iEstimateTurn;
};

#endif
