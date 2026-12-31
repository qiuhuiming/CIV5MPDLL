#pragma once

#ifndef CIV5_LABOR_POWER_H
#define CIV5_LABOR_POWER_H

class CvPlayer;
class CvCity;
class CvPlot;
class CvUnit;

// Labor Power takes the place of worker units when a game is set up with GAMEOPTION_SP_CITY_CREWS.
// Every city stores a number of laborers (CvCity::GetLaborPower). It grows with the size level of the city, by training and
// by transfers, and a cap for each size level limits it. The laborers do the work of their own city: they improve its land
// by themselves, build the roads that the player plans and carry out the player's orders. Only the player moves them to another city.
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
		STEP_SEA = 70,				// water without a resource, for laborers without other work
		NO_STEP = 99
	};

	// Kinds of rows in LaborPower_Bonuses. For a new one add its name to the list in the .cpp file and its Sum to the reader of the number
	enum BonusKind
	{
		BONUS_SPEED,
		BONUS_NEW_CITY_SPEED,
		BONUS_AT_SEA,
		BONUS_CAP,
		BONUS_TRAINING_COST,
		BONUS_NEED_UNOWNED,
		BONUS_NEED_ENEMY,
		BONUS_TRANSFER_TURNS,
		BONUS_ENEMY_LAND_PER_UNIT,
		BONUS_TRAVEL_TURNS,
		BONUS_ADOPTION_GIFT,		// from here on gifts: each row counts by itself
		BONUS_NEW_CITY_GIFT,
		BONUS_REFILL_INTERVAL,
		NUM_BONUS_KINDS
	};

	struct Laborer
	{
		int iCity;		// it is one of the number that this city stores
		int iPlot;		// its site, or -1
		int iFree;		// first turn on which it can work: until then it is missing, or on the way to or from a tile outside of own land
		int iDepart;	// turn on which it sets off to its site, or -1
		int iStand;		// tile where its last work ended if that was a road or outside of own land, or -1: the next way begins there
		int iWait;		// last turn on which it waits there for an order, or -1 in own land
		bool bLost;		// missing until iFree: only in saves of a DLL where the enemy drove laborers away
	};

	struct Site
	{
		BuildTypes eBuild;
		int iStep;
		int iCity;		// all laborers on it belong to this city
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

	// Laborers that the player sends to another city. They belong to no city until they are there
	struct Transfer
	{
		int iFrom;
		int iTo;
		int iCount;
		int iArrival;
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

	struct RoadPreview
	{
		std::vector<int> aiPlots;
		int iPoint;			// the first chosen tile that cannot be reached, or -1
		int iTiles;			// still to build
		int iTurns;			// estimate, or -1
		int iUpkeep;		// gold per turn that the player will pay
		int iOwn, iNeutral, iEnemy;	// tiles to build by land
		PlayerTypes eEnemy;	// first enemy whose land the road crosses
		RouteTypes eRoute;	// the best that the player can build, if the wanted one is none
	};

	// Tiles of a city where nobody works yet: what laborers would do by themselves, and orders that could go on
	struct Waiting
	{
		int iAll, iRepair, iNewLand, iLocked, iWorked, iResource, iRest;
		int iSea;		// those of the rest that are water without a resource
		int iOrders;	// not in iAll
	};

	// Laborers of a city: working, idle, on the way or missing. And those that other cities sent to it
	struct CityCount
	{
		int iLaborers, iWorking, iIdle, iTravelling, iMissing;
		int iIncoming;
	};

	CvLaborPower();
	void Init(CvPlayer* pPlayer);
	void Reset();
	void Read(FDataStream& kStream);
	void Write(FDataStream& kStream) const;

	static bool IsEnabled();
	static bool IsWorker(UnitTypes eUnit);			// a worker unit while laborers take their place
	bool IsLaborPowerBuild(BuildTypes eBuild) const;		// the player's worker unit can do it
	static bool IsBuildDomainValid(const CvPlot* pPlot, BuildTypes eBuild);
	static void ResetTables();
	static void LoadBonuses();						// with the other data of the database
	void PlotLost(int iPlot);						// the tile was land of this player until now
	static int GetLevel(const CvCity* pCity);		// place of its size among the size levels, from 1
	static int GetCap(const CvCity* pCity);			// most laborers for a city of its size

	// The numbers of this player, with all bonuses. Nothing else reads the Defines
	int Sum(BonusKind eKind, BuildTypes eBuild = NO_BUILD) const;		// all rows of a kind whose source the player has
	int GetTrainingCost() const;
	int GetTravelTurns() const;				// to a tile outside of own land and back
	int GetTransferTurns() const;			// to another city
	int GetMaxOnTile() const;
	int GetNeedOutside(bool bEnemy, bool bRepair) const;	// laborers for a tile outside of own land
	int GetEnemyLandPerUnit() const;		// laborers in enemy land for each unit there
	int GetNewCityTurns() const;
	int GetWaitOutsideTurns() const;
	int GetMaxDistanceOutside() const;
	int GetRoadStepTiles() const;
	int GetAIBonusShare() const;

	void DoTurn();

	// Orders of the player. They check the rules again and return false if they are not possible.
	// Every machine calls them in the same order: from Lua with SendAndExecuteLuaFunctionPostpone
	bool OrderBuild(CvPlot* pPlot, BuildTypes eBuild);
	bool CancelOrder(CvPlot* pPlot);
	bool LeaveAlone(CvPlot* pPlot, bool bLeave);
	bool MoveOrder(CvPlot* pPlot, int iRoad, int iMove);		// the order for a tile, or a road if iRoad is not -1
	bool SendLaborers(CvCity* pFrom, CvCity* pTo, int iCount);
	int PlanRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, bool bUrgent);		// ID or -1
	bool CancelRoad(int iID);

	// Questions of the screen. The texts are keys, NULL means that nothing is in the way
	const char* WhyNotBuild(CvPlot* pPlot, BuildTypes eBuild) const;
	const char* WhyNotTransfer(const CvCity* pFrom, const CvCity* pTo, int iCount) const;		// with NULL for one city only the other is checked
	const char* PreviewRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, RoadPreview& kPreview) const;
	const char* WhyStopped(CvPlot* pPlot, BuildTypes eBuild, int iStep) const;
	bool IsBlockedNextDoor(const CvPlot* pPlot, BuildTypes eBuild) const;		// only by the same work on a neighboring tile that is not finished
	BuildTypes GetWantedBuild(CvPlot* pPlot, int& iStep) const;
	bool IsLeftAlone(const CvPlot* pPlot) const;
	int GetOrderCity(const Order& kOrder) const;		// whose list, -1 for the one of the roads
	void GetLists(std::map<int, std::vector<int> >& kLists) const;		// city or -1 -> places in GetOrders(), the first one of the list first
	void GetQueue(std::vector<QueueItem>& aQueue) const;				// the list of the roads
	CvCity* GetGoal(const Transfer& kTransfer) const;		// where the laborers arrive: the giver if the city was lost, NULL if both were
	int GetIncoming(int iCity) const;
	int GetRoom(const CvCity* pCity) const;				// laborers that can still come, below 0 above the cap
	int GetToGive(const CvCity* pCity) const;			// most laborers that the city can send now
	int CountWorkingToSend(const CvCity* pCity, int iCount) const;		// of iCount that leave, those who have work now
	void GetAvailable(const CvCity* pCity, CvPlot* pPlot, BuildTypes eBuild, std::vector<int>& aiTurns) const;		// turns until each laborer of the city can begin that would come for an order
	int GetTurnsWith(CvPlot* pPlot, BuildTypes eBuild, std::vector<int> aiArrival, int iStart) const;	// arrival: turns until a laborer can begin
	int GetRate(BuildTypes eBuild, const CvCity* pCity, int iTurn) const;
	int GetTurns(CvPlot* pPlot, BuildTypes eBuild, int iLaborers) const;
	int GetNeed(const CvPlot* pPlot, BuildTypes eBuild) const;						// laborers before work goes on
	int GetSiteTurnsLeft(int iPlot) const;		// -1 while nobody works there
	void GetSiteLaborers(int iPlot, int iTurn, int& iWorking, int& iComing, int& iArrival) const;	// iWorking: can work on iTurn
	int GetEnemyLandCap(PlayerTypes eEnemy) const;
	int GetEnemyLandUsed(PlayerTypes eEnemy) const;
	void CountLaborers(std::map<int, CityCount>& kCities) const;		// all cities at once
	void CountWaiting(std::map<int, Waiting>& kCities, int iOnlyCity = -1) const;
	bool SuggestRoad(CvCity* pCity, CvPlot*& pFrom, RoadPreview& kPreview) const;	// to the nearest connected city
	const std::set<int>& GetLeftAlone() const { return m_kLeftAlone; }
	bool IsNeedsRoad(int iPlot, RouteTypes eRoute) const;
	BuildTypes GetRoadBuild(const CvPlot* pPlot, RouteTypes eRoute) const;		// a new road, or the repair of an old one
	CvCity* GetSiteCity(const CvPlot* pPlot) const;		// the one that can work the tile, or the nearest
	const CvCity* GetSupplier(const CvPlot* pPlot, BuildTypes eBuild, const char** pszWhy = NULL) const;		// the one whose laborers do the work, or NULL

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
	UnitTypes GetWorkerUnit() const;			// of this civilization, or the default of the class. All that depends on the unit reads it here
	UnitTypes GetTrainingUnit() const;			// the same, or NO_UNIT if this player never trains
	bool IsPuppetWithoutTraining(const CvCity* pCity, bool bGold) const;	// bought only where the game lets the player buy units in puppets, see CvCity::IsCanPurchase
	const char* WhyNotTrain(const CvCity* pCity, bool bGold = false) const;		// ignores what is already in the queue. bGold: bought
	bool CanTrain(const CvCity* pCity, UnitTypes eUnit, bool bContinue, bool bTestVisible, bool bWillPurchase, CvString* toolTipSink) const;
	bool Train(CvCity* pCity, bool bGold);		// false without room: nothing happens
	void CleanQueue(CvCity* pCity) const;		// takes the entry out of the queue of a city without room
	int CountQueued(const CvCity* pCity) const;
	bool WantsTraining(const CvCity* pCity, bool bUrgent) const;		// for the computer: enough work waits
	bool TrainsNext(const CvCity* pCity) const;		// for the computer: before anything else

	// Rewards that were a worker: one laborer for the city nearest to pNear that is below its cap.
	// If all are full, the nearest one gets it above its cap. Never a city that is being razed: NULL without another one
	CvCity* GetRewardCity(const CvPlot* pNear) const;
	CvCity* GiveReward(const CvPlot* pNear);
	// Gifts of LaborPower_Bonuses. The first two also above the cap
	void PolicyAdopted(PolicyTypes ePolicy);
	void CityFounded(CvCity* pCity);
	void DoRefills();
	bool IsShortOfLaborers() const;		// for the computer: whether to demand one from a city-state

protected:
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
	typedef std::map<int, std::vector<Job> > CityJobs;		// city -> its automatic work, the first one first
	struct Candidate
	{
		int iPlace;		// of the order that it works on, or -1
		int iTurns, iStep, iLaborer;
		bool operator<(const Candidate& other) const;
	};
	struct RoadTile
	{
		int iPlot, iValue, iRank;
		RouteTypes eRoute;
		bool operator<(const RoadTile& other) const;
	};

	struct Position
	{
		int iList, iPlace;		// iList: city, or -1 for the list of the roads
	};
	typedef std::map<int, Position> Positions;		// tile of an order or an urgent road -> its place

	bool IsAI() const;
	void Give(CvCity* pCity, int iCount);
	void RemoveWorkers();
	void UpdateTransfers();
	void UpdateNumbers();
	void UpdateLaborers();
	void UpdateSites();
	void Assign(int iTurn);
	void Work();
	bool Done();				// after an order that changed something
	void CollectJobs(CityJobs& kJobs, int iTurn, int iOnlyCity = -1) const;
	void AssignJobs(CityJobs& kJobs, int iLow, int iHigh, int iTurn);
	void AssignOrders(int iTurn);
	void AssignOrder(const Order& kOrder, int iCity, int iPlace, int iTurn, const Positions& kPositions);
	void AssignQueue(int iTurn, const Positions& kPositions);
	void AssignRoads(int iTurn);
	void AssignTiles(std::vector<RoadTile>& aTiles, bool bUrgent, int iTurn, int iPosition, bool bOne, const Positions& kPositions);
	bool AssignCrew(CvPlot* pPlot, BuildTypes eBuild, int iStep, bool bInterrupt, int iTurn, int iPosition, const Positions& kPositions);
	void CollectAIRoads(std::vector<RoadTile>& aTiles) const;
	void RankRoad(const RoadPlan& kPlan, std::vector<RoadTile>& aTiles) const;
	void CollectCandidates(int iCity, const CvPlot* pPlot, bool bInterrupt, int iTurn, int iList, int iPosition, const Positions& kPositions, std::vector<Candidate>& aCandidates) const;
	void GetPositions(Positions& kPositions) const;
	bool IsWorthIt(const Job& kJob, int iTurns, int iTurn) const;		// is there room for one more laborer who saves a turn?
	int GetStep(const Laborer& kLaborer) const;		// NO_STEP without a site
	bool IsIdle(const Laborer& kLaborer, int iTurn) const;
	bool HasIdle(int iTurn, int iOnlyCity = -1) const;
	void StartSite(Job& kJob, int iLaborer, int iTurn, int iTurns);
	void Leave(Laborer& kLaborer) const;
	void Release(int iLaborer);
	void DropSite(int iPlot);
	void ChooseToSend(int iCity, int iCount, std::vector<int>& aiLaborers) const;
	int GetNextRank() const;
	bool IsInReach(const CvPlot* pFrom, const CvPlot* pPlot, int iRange) const;
	int GetTravel(const Laborer& kLaborer, const CvPlot* pPlot) const;
	bool IsBeginningNextDoor(const Job& kJob) const;
	BuildTypes ChooseAutomaticBuild(CvPlot* pPlot, int& iStep) const;
	BuildTypes GetUniqueBuild(CvPlot* pPlot, ResourceTypes eResource) const;
	BuildTypes GetTerrainBuild(CvPlot* pPlot, bool bResource, bool& bClears) const;		// bClears: it removes the feature of its row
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
	bool IsMinorLandForRoads(const CvPlot* pPlot) const;
	const char* WhyNotLand(const CvPlot* pPlot, BuildTypes eBuild, int iStep) const;
	bool IsOrderedSite(int iPlot) const;
	void AddOrderedSites(PlayerTypes eOwner, std::set<int>& kPlots) const;
	bool IsTakenByOthers(const CvPlot* pPlot) const;		// laborers of a third player are there by an order
	const char* WhyTaken(const CvPlot* pPlot) const;
	bool FindRoad(CvPlot* pFrom, CvPlot* pTo, RouteTypes eRoute, std::vector<int>& aiPlots) const;
	bool NeedsRoad(const CvPlot* pPlot, RouteTypes eRoute) const;
	RouteTypes GetUsableRoute(RouteTypes eRoute) const;

	CvPlayer* m_pPlayer;
	std::vector<Laborer> m_aLaborers;
	std::map<int, Site> m_kSites;
	std::vector<Order> m_aOrders;
	std::vector<RoadPlan> m_aRoads;
	std::vector<Transfer> m_aTransfers;
	std::set<int> m_kLeftAlone;		// tiles that laborers do not touch by themselves
	int m_iNextRoad;
	bool m_bCapitalBonus;			// the first capital got its laborer
};

#endif
