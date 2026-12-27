#pragma once

#ifndef CIV5_LABOR_POWER_H
#define CIV5_LABOR_POWER_H

class CvPlayer;
class CvCity;
class CvPlot;
class CvUnit;

// Labor Power takes the place of worker units when a game is set up with GAMEOPTION_SP_CITY_CREWS.
// Every city stores a number of laborers (CvCity::GetLaborPower). It grows with the size level of the city, by training and
// by transfers, and a cap for each size level limits it. The laborers improve land by themselves, build the roads
// that the player plans and carry out the player's orders. Cities that are connected to the capital share
// their laborers. Travel follows the fastest legal city route. Visitors without work go home.
// Everything here runs in the game core in the same way on every machine of a multiplayer game.
// The numbers are the LABOR_POWER_ rows of Defines and the table CityScale_LaborPowerCap. Technologies, policies, buildings
// and traits change them by the rows of LaborPower_Bonuses. Nothing of that is saved: it is added up from what the player has.
class CvLaborPower
{
public:
	// How urgent a job is. Smaller numbers come first
	enum Step
	{
		STEP_ORDER = 10,			// the player's order
		STEP_URGENT_ROAD = 11,
		STEP_NEW_LAND = 15,			// resources and repairs of puppets and captured cities
		STEP_LOCKED = 20,			// tiles with a locked citizen
		STEP_WORKED = 25,
		STEP_ROAD = 30,
		STEP_RESOURCE = 40,			// luxuries and strategic resources
		STEP_REST = 50,
		STEP_CLEAR = 60,			// city-states: farms in place of jungle, for laborers without other work
		STEP_SEA = 70,				// water without a resource: only for laborers of the city itself without other work
		NO_STEP = 99
	};

	// Kinds of rows in LaborPower_Bonuses. For a new one add its name to the list in the .cpp file and its Sum to the reader of the number
	enum BonusKind
	{
		BONUS_SPEED,
		BONUS_NEW_CITY_SPEED,
		BONUS_AT_SEA,
		BONUS_COAST_SHARES,
		BONUS_CAP,
		BONUS_TRAINING_COST,
		BONUS_NEED_UNOWNED,
		BONUS_NEED_ENEMY,
		BONUS_TRANSFER_TURNS,
		BONUS_ENEMY_LAND_PER_UNIT,
		BONUS_LAND_MOVES,
		BONUS_SEA_MOVES,
		NUM_BONUS_KINDS
	};

	struct Laborer
	{
		int iHome;		// city that the laborer belongs to: it is one of the number that the city stores
		int iAt;		// city that it works for now
		int iFree;		// first turn on which it can work: it travels or is missing until then
		int iPlot;		// its site, or -1
		int iLast;		// tile outside of a city where it stands, or -1
		int iWait;		// last turn on which it waits there for an order
		bool bLost;		// missing until iFree, not travelling
		int iDepart;	// first turn of its last trip, and where it came from
		int iFromAt, iFromLast;
		int iBlocked;	// first turn waiting for this route to reopen, or -1
		int Ready() const { return iBlocked < 0 ? iFree : MAX_INT; }
		bool Travelling() const { return iDepart >= 0 && iFromAt != iAt; }
	};

	struct Site
	{
		BuildTypes eBuild;
		int iStep;
	};

	struct Order
	{
		int iPlot;
		BuildTypes eBuild;
		int iRank;					// place in its list: that of a city, or the one of the roads for a tile outside of own land
		const char* szStopped;		// why it does not go on, or NULL. Not saved
	};

	struct RoadPlan
	{
		int iID;
		RouteTypes eRoute;
		bool bUrgent;				// before the laborers' own work. The others come last in the list
		std::vector<int> aiPlots;	// from start to end, without cities
		std::vector<int> aiPoints;	// tiles that the player chose
		int iRank;
		const char* szStopped;
	};

	// A laborer that the player sends to another city. It belongs to no city until it is there
	struct Transfer
	{
		int iID;
		int iFrom;		// city that gave it, or -1 after the city was lost
		int iTo;
		int iTurn;		// turn of the order: until it ends the player can take it back
		int iArrival;
		int iBefore;	// laborers of the giver before, with those on the way to it
		bool bBack;		// the city that should get it was lost
		Laborer kOrigin;	// physical location and any unfinished trip at the time of the order
		int iStart;		// first turn of the leg from kOrigin.iAt to iTo
		int iBlocked;
		int iModifier;	// legacy TRANSFER_TURNS rows, fixed when the order is placed
		bool Blocked() const { return iBlocked >= 0 || kOrigin.iBlocked >= 0; }
	};

	// Roads and orders for tiles outside of own land in one list, the first one gets its laborers first
	struct QueueItem
	{
		bool bLater;		// a road that is not urgent
		int iRank;
		bool bRoad;
		int iIndex;			// in the list of orders or roads
		bool operator<(const QueueItem& other) const;
	};
	enum Move { MOVE_TOP = -2, MOVE_UP = -1, MOVE_DOWN = 1, MOVE_BOTTOM = 2 };

	struct Available
	{
		int iCity;			// where the laborer is now
		int iTurns;			// until it can begin
	};

	struct RoadPreview
	{
		std::vector<int> aiPlots;
		int iPoint;			// the first chosen tile that cannot be reached, or -1
		int iTiles;			// still to build
		int iTurns;			// estimate, or -1
		int iUpkeep;		// gold per turn that the player will pay
		int iOwn, iNeutral, iEnemy;	// tiles to build by land
		PlayerTypes eEnemy;	// first enemy whose land the road crosses
	};

	// Work that waits in a city
	struct Waiting
	{
		int iAll, iRepair, iNewLand, iLocked, iWorked, iResource, iRest;
		int iSea;		// those of the rest that are water without a resource
	};

	// Laborers of a city: those that belong to it are working, idle, on the way or missing
	struct CityCount
	{
		int iLaborers, iWorking, iIdle, iTravelling, iMissing;
		int iAway;					// of these, at another city
		int iHelpers;				// of other cities, here
		int iIncoming, iOutgoing;	// transfers
	};

	CvLaborPower();
	void Init(CvPlayer* pPlayer);
	void Reset();
	void Read(FDataStream& kStream);
	void Write(FDataStream& kStream) const;

	static bool IsEnabled();
	static bool IsWorker(UnitTypes eUnit);			// a worker unit while laborers take their place
	static bool IsLaborPowerBuild(BuildTypes eBuild);
	static void ResetTables();
	static void LoadBonuses();						// with the other data of the database
	static void UnitEntered(const CvUnit* pUnit, const CvPlot* pPlot);
	void PlotLost(int iPlot);						// the tile was land of this player until now
	static int GetLevel(const CvCity* pCity);		// place of its size among the size levels, from 1
	static int GetCap(const CvCity* pCity);			// most laborers for a city of its size

	// The numbers of this player, with all bonuses. Nothing else reads the Defines
	int Sum(BonusKind eKind, BuildTypes eBuild = NO_BUILD) const;		// all rows of a kind whose source the player has
	int GetTrainingCost() const;
	int GetLocalTravelTurns() const;				// legacy travel for local work outside the borders
	int GetTravelTurns(int iFrom, int iTo, int& iFromPort, int& iToPort) const;
	int GetMaxOnTile() const;
	int GetNeedOutside(bool bEnemy, bool bRepair) const;	// laborers for a tile outside of own land
	int GetEnemyLandPerUnit() const;		// laborers in enemy land for each unit there
	int GetNewCityTurns() const;
	int GetWaitOutsideTurns() const;
	int GetMaxDistanceOutside() const;
	int GetRoadStepTiles() const;
	int GetLostOnSiteTurns() const;
	int GetLostWithCityTurns() const;
	int GetAIBonusShare() const;

	void DoTurn();

	// Orders of the player. They check the rules again and return false if they are not possible.
	// Every machine calls them in the same order: from Lua with SendAndExecuteLuaFunctionPostpone
	bool OrderBuild(CvPlot* pPlot, BuildTypes eBuild);
	bool CancelOrder(CvPlot* pPlot);
	bool LeaveAlone(CvPlot* pPlot, bool bLeave);
	bool MoveOrder(CvPlot* pPlot, int iRoad, int iMove);		// the order for a tile, or a road if iRoad is not -1
	bool SetPriority(CvCity* pCity, bool bPriority);
	bool SetLocked(CvCity* pCity, bool bLocked);		// its laborers work only on its own tiles
	int SendLaborer(CvCity* pFrom, CvCity* pTo);		// ID of the transfer or -1
	bool UndoTransfer(int iID);							// -1: the last one
	int PlanRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, bool bUrgent);		// ID or -1
	bool CancelRoad(int iID);

	// Questions of the screen. The texts are keys, NULL means that nothing is in the way
	const char* WhyNotBuild(CvPlot* pPlot, BuildTypes eBuild) const;
	const char* WhyNotTransfer(const CvCity* pFrom, const CvCity* pTo, int* piTurns = NULL, int* piCity = NULL, int* piLaborer = NULL) const;		// without pTo only the giver is checked
	const char* WhyNotUndo(const Transfer& kTransfer) const;
	const char* PreviewRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, RoadPreview& kPreview) const;
	const char* WhyStopped(CvPlot* pPlot, BuildTypes eBuild, int iStep) const;
	bool IsBlockedNextDoor(const CvPlot* pPlot, BuildTypes eBuild) const;		// only by the same work on a neighboring tile that is not finished
	BuildTypes GetWantedBuild(CvPlot* pPlot, int& iStep) const;
	bool IsLeftAlone(const CvPlot* pPlot) const;
	bool IsPriority(const CvCity* pCity) const;
	bool IsLocked(int iCity) const;
	bool IsInPool(const CvCity* pCity) const;			// does the city share laborers with the capital?
	int CountPool() const;
	int GetOrderCity(const Order& kOrder) const;		// whose list, -1 for the one of the roads
	void GetOrdersOf(int iCity, std::vector<int>& aiOrders) const;		// places in GetOrders(), the first one of the list first
	void GetQueue(std::vector<QueueItem>& aQueue) const;				// the list of the roads
	int GetIncoming(int iCity) const;
	int GetRoom(const CvCity* pCity) const;				// laborers that can still come, below 0 above the cap
	void GetAvailable(CvPlot* pPlot, std::vector<Available>& aLaborers) const;		// for a tile of a city, those that would come
	int GetTurnsWith(CvPlot* pPlot, BuildTypes eBuild, std::vector<int> aiArrival, int iStart) const;	// arrival: turns until a laborer can begin
	int GetRate(BuildTypes eBuild, const CvCity* pCity, int iTurn) const;
	int GetTurns(CvPlot* pPlot, BuildTypes eBuild, int iLaborers) const;
	int GetNeed(const CvPlot* pPlot, BuildTypes eBuild) const;						// laborers before work goes on
	int GetSiteTurnsLeft(int iPlot) const;
	void GetSiteLaborers(int iPlot, int iTurn, int& iWorking, int& iComing, int& iArrival) const;	// iWorking: can work on iTurn
	int GetEnemyLandCap(PlayerTypes eEnemy) const;
	int GetEnemyLandUsed(PlayerTypes eEnemy) const;
	void CountLaborers(std::map<int, CityCount>& kCities) const;		// all cities at once
	Waiting CountWaiting(const CvCity* pCity) const;
	bool SuggestRoad(CvCity* pCity, CvPlot*& pFrom, RoadPreview& kPreview) const;	// to the nearest connected city
	const std::set<int>& GetLeftAlone() const { return m_kLeftAlone; }
	bool IsNeedsRoad(int iPlot, RouteTypes eRoute) const;
	BuildTypes GetRoadBuild(const CvPlot* pPlot, RouteTypes eRoute) const;		// a new road, or the repair of an old one
	CvCity* GetSiteCity(const CvPlot* pPlot) const;

	const std::vector<Laborer>& GetLaborers() const { return m_aLaborers; }
	const std::map<int, Site>& GetSites() const { return m_kSites; }
	const std::vector<Order>& GetOrders() const { return m_aOrders; }
	const std::vector<RoadPlan>& GetRoads() const { return m_aRoads; }
	const std::vector<Transfer>& GetTransfers() const { return m_aTransfers; }

	// The number of a city: size levels, the first capital, and a new owner
	void UpdateCity(CvCity* pCity);
	void GiveCapitalBonus();
	void Changed() const;				// tells the screens
	void NumbersChanged();				// somebody changed the number of a city, or tiles: laborers come, go or turn to other work at once

	// Training: the worker unit of the civilization is the entry in the production list, and no unit comes out of it
	UnitTypes GetTrainingUnit() const;			// NO_UNIT if this player never trains
	const char* WhyNotTrain(const CvCity* pCity) const;		// ignores what is already in the queue
	bool CanTrain(const CvCity* pCity, UnitTypes eUnit, bool bContinue, bool bTestVisible, bool bWillPurchase, CvString* toolTipSink) const;
	bool Train(CvCity* pCity, bool bGold);		// false without room: nothing happens
	void CleanQueue(CvCity* pCity) const;		// takes the entry out of the queue of a city without room
	int CountQueued(const CvCity* pCity) const;
	bool WantsTraining(const CvCity* pCity, bool bUrgent) const;		// for the computer: enough work waits
	bool TrainsNext(const CvCity* pCity) const;		// for the computer: before anything else

	// Rewards that were a worker: finishes one tile of the city nearest to pNear
	CvPlot* GetRewardPlot(const CvPlot* pNear, BuildTypes& eBuild) const;
	CvPlot* FinishRewardPlot(const CvPlot* pNear);

protected:
	struct Dispatch;
	struct Job
	{
		CvPlot* pPlot;
		int iPlot;
		BuildTypes eBuild;
		int iStep;
		int iLeft;			// work left
		std::vector<int> aiArrival;		// laborers on it: turns until they can work
		bool bStarted;
		bool bRepair;
		bool operator<(const Job& other) const;
	};
	struct CityJobs
	{
		CvCity* pCity;
		int iID;
		bool bPool;
		std::vector<Job> aJobs;
	};
	struct Candidate
	{
		bool bOrder;		// works on another order
		int iTurns, iStep, iPosition, iLaborer, iTo;
		bool operator<(const Candidate& other) const;
	};
	struct RoadTile
	{
		int iPlot, iValue, iRank;
		RouteTypes eRoute;
		bool operator<(const RoadTile& other) const;
	};

	enum Source { FROM_ALL, FROM_OWN, FROM_OTHERS };		// laborers of the city whose list it is, or of the others
	struct Position
	{
		int iCity, iPlace;		// list and place in it
	};

	bool IsAI() const;
	void RemoveWorkers();
	void UpdateLaborers(int iTurn);
	void UpdateSites(bool bWork);
	void Assign(int iTurn);
	void Work();
	void CollectJobs(std::vector<CityJobs>& aCities, int iTurn, int iOnlyCity = -1) const;
	void AssignLocal(Dispatch& kPlan, std::vector<CityJobs>& aCities, int iLow, int iHigh, int iTurn);
	void AssignPool(Dispatch& kPlan, std::vector<CityJobs>& aCities, int iLow, int iHigh, int iTurn);
	void AssignPriority(Dispatch& kPlan, std::vector<CityJobs>& aCities, int iTurn);
	void AssignOrders(Dispatch& kPlan, int iTurn);
	void AssignOrder(Dispatch& kPlan, const Order& kOrder, int iCity, int iPlace, Source eSource, int iTurn, const std::map<int, Position>& kPositions);
	void AssignQueue(Dispatch& kPlan, int iTurn, const std::map<int, Position>& kPositions);
	void SendHome(Dispatch& kPlan, int iTurn);
	void UpdateTransfers(int iTurn, Dispatch& kPlan);
	void UpdateLeg(Dispatch& kPlan, int iTurn, int iFrom, int iTo, int& iStart, int& iArrival, int& iBlocked, int iModifier = 0) const;
	void UpdateTrip(Dispatch& kPlan, Laborer& c, int iTurn) const;
	bool Done();				// after an order that changed something
	void AssignRoads(Dispatch& kPlan, int iTurn);
	void AssignTiles(Dispatch& kPlan, std::vector<RoadTile>& aTiles, bool bUrgent, int iTurn, int iPosition, bool bOne, const std::map<int, Position>& kPositions);
	void CollectAIRoads(std::vector<RoadTile>& aTiles) const;
	void RankRoad(const RoadPlan& kPlan, std::vector<RoadTile>& aTiles) const;
	bool AssignLaborers(Dispatch& kPlan, CvPlot* pPlot, BuildTypes eBuild, int iStep, bool bInterrupt, int iTurn, int iPosition, const std::map<int, Position>& kPositions);
	void CollectCandidates(Dispatch& kPlan, const CvPlot* pPlot, const CvCity* pSiteCity, bool bInterrupt, int iTurn, int iList, int iPosition, Source eSource, const std::map<int, Position>& kPositions, std::vector<Candidate>& aCandidates) const;
	void GetPositions(std::map<int, Position>& kPositions) const;
	void Support(Dispatch& kPlan, Job& kJob, int iCity, int iTurn, const std::vector<Candidate>& aCandidates, int iCap);
	bool MayTurnTo(const Dispatch& kPlan, int iLaborer, const Job& kJob, int iCity) const;
	int FinishDelay(int iPlot, int iTurn) const;
	void StartSite(Job& kJob, int iLaborer, int iCity, int iTurn, int iTurns);
	bool IsWorthIt(const Job& kJob, int iTurns, int iTurn) const;		// is there room for one more laborer who saves a turn?
	bool MayWorkOn(const Laborer& kLaborer, int iCity) const;		// locked laborers stay on the tiles of their city. -1: land outside
	int FindLaborerToSend(int iCity, int iTo, int& iTurns) const;
	void UpdateNumbers();
	int GetNextRank() const;
	int GetWaitingJobs(const CityJobs& kCity, int iLow, int iHigh) const;
	bool IsPoolInReach(const CvPlot* pPlot) const;
	bool IsInReach(const CvPlot* pFrom, const CvPlot* pPlot, int iRange) const;
	int GetTravel(Dispatch& kPlan, const Laborer& kLaborer, const CvPlot* pPlot, const CvCity* pSiteCity, bool bPoolInReach, int& iTo) const;
	bool IsLeaving(const Laborer& kLaborer) const;		// sets off when this turn ends, so it can still be called back
	void Give(int iLaborer, int iPlot);
	void Depart(Laborer& kLaborer, int iCity, int iTurn, int iTurns) const;
	void Recall(Laborer& kLaborer) const;
	void DropSite(int iPlot);
	bool IsAtEmptySea(const Laborer& kLaborer) const;
	bool IsBeginningNextDoor(const Job& kJob) const;
	void LoseSite(int iPlot);
	BuildTypes ChooseAutomaticBuild(CvPlot* pPlot, int& iStep) const;
	BuildTypes GetUniqueBuild(CvPlot* pPlot, ResourceTypes eResource) const;
	bool Advance(CvPlot* pPlot, BuildTypes eBuild, int iLaborers, int iRate, bool bAutomatic) const;
	bool FinishRoads();
	void SetStopped(const char*& szOld, const char* szNew, int iPlot, int iRoad);
	bool IsOwnLand(const CvPlot* pPlot) const;
	bool IsEnemyLand(const CvPlot* pPlot) const;
	bool IsSpecialAccess(const CvPlot* pPlot) const;
	bool IsRepairOfBuildable(const CvPlot* pPlot) const;
	bool CanWorkAtSea() const;
	bool IsEnemyOn(const CvPlot* pPlot) const;
	bool IsOwnTroopNear(const CvPlot* pPlot) const;
	const char* WhyNotLand(const CvPlot* pPlot, BuildTypes eBuild, int iStep) const;
	bool IsOrderedSite(int iPlot) const;
	void AddOrderedSites(PlayerTypes eOwner, std::set<int>& kPlots) const;
	bool IsTakenByOthers(const CvPlot* pPlot) const;		// laborers of a third player are there by an order
	const char* WhyTaken(const CvPlot* pPlot) const;
	bool FindRoad(CvPlot* pFrom, CvPlot* pTo, RouteTypes eRoute, std::vector<int>& aiPlots) const;
	bool NeedsRoad(const CvPlot* pPlot, RouteTypes eRoute) const;
	RouteTypes GetUsableRoute(RouteTypes eRoute) const;
	int FindCity(const std::vector<CityJobs>& aCities, int iID) const;

	CvPlayer* m_pPlayer;
	std::vector<Laborer> m_aLaborers;
	std::map<int, Site> m_kSites;
	std::vector<Order> m_aOrders;
	std::vector<RoadPlan> m_aRoads;
	std::vector<Transfer> m_aTransfers;
	std::set<int> m_kPriority;		// cities whose work comes before that of the others
	std::set<int> m_kLocked;		// cities whose laborers do not leave
	std::set<int> m_kLeftAlone;		// tiles that laborers do not touch by themselves
	int m_iNextRoad;
	int m_iNextTransfer;
	bool m_bCapitalBonus;			// the first capital got its laborer
};

#endif
