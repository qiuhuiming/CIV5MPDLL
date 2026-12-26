#include "CvGameCoreDLLPCH.h"
#include "CvSiegeLog.h"
#include "LintFree.h"

// SiegeLog.csv, numbers only:
//	turn,B,who,attacker,army,owner,city,x,y,strategy,units,strength
//	turn,A,who,attacker,army,owner,city,x,y,units,strength
//	turn,E,who,attacker,army,owner,city,units,strength,reason
//	turn,K,killer,killerTribe,killed,killedTribe,unitType,x,y
//	turn,C,old,new,city,x,y,population

//	--------------------------------------------------------------------------------
/// The file. Only asked for while the log is on
static FILogFile* GetFile()
{
	return LOGFILEMGR.GetLog("SiegeLog.csv", FILogFile::kDontTimeStamp);
}

//	--------------------------------------------------------------------------------
/// Does the game write the logs of the AI?
bool CvSiegeLog::IsOn()
{
	return GC.getLogging() && GC.getAILogging();
}

//	--------------------------------------------------------------------------------
/// An army sets out for a city, or turns to the next one
void CvSiegeLog::Begin(Who eWho, PlayerTypes eAttacker, int iArmy, const CvCity& kCity, int iStrategy, int iUnits, int iStrength)
{
	if(!IsOn())
		return;
	FILogFile* pLog = GetFile();
	if(pLog != NULL)
		pLog->Msg("%d,B,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", GC.getGame().getGameTurn(), (int)eWho, (int)eAttacker, iArmy, (int)kCity.getOwner(), kCity.GetID(), kCity.getX(), kCity.getY(), iStrategy, iUnits, iStrength);
}

//	--------------------------------------------------------------------------------
/// It begins to attack
void CvSiegeLog::Attack(Who eWho, PlayerTypes eAttacker, int iArmy, const CvCity& kCity, int iUnits, int iStrength)
{
	if(!IsOn())
		return;
	FILogFile* pLog = GetFile();
	if(pLog != NULL)
		pLog->Msg("%d,A,%d,%d,%d,%d,%d,%d,%d,%d,%d", GC.getGame().getGameTurn(), (int)eWho, (int)eAttacker, iArmy, (int)kCity.getOwner(), kCity.GetID(), kCity.getX(), kCity.getY(), iUnits, iStrength);
}

//	--------------------------------------------------------------------------------
/// It is over
void CvSiegeLog::End(Who eWho, PlayerTypes eAttacker, int iArmy, PlayerTypes eCityOwner, int iCityID, int iUnits, int iStrength, int iReason)
{
	if(!IsOn())
		return;
	FILogFile* pLog = GetFile();
	if(pLog != NULL)
		pLog->Msg("%d,E,%d,%d,%d,%d,%d,%d,%d,%d", GC.getGame().getGameTurn(), (int)eWho, (int)eAttacker, iArmy, (int)eCityOwner, iCityID, iUnits, iStrength, iReason);
}

//	--------------------------------------------------------------------------------
/// A unit died in a fight. Only units that can fight are written
void CvSiegeLog::Kill(PlayerTypes eKiller, int iKillerTribe, PlayerTypes eKilled, int iKilledTribe, int iUnitType, int iX, int iY)
{
	if(!IsOn())
		return;
	const CvUnitEntry* pkUnit = GC.getUnitInfo((UnitTypes)iUnitType);
	if(pkUnit == NULL || (pkUnit->GetCombat() <= 0 && pkUnit->GetRangedCombat() <= 0))
		return;
	FILogFile* pLog = GetFile();
	if(pLog != NULL)
		pLog->Msg("%d,K,%d,%d,%d,%d,%d,%d,%d", GC.getGame().getGameTurn(), (int)eKiller, iKillerTribe, (int)eKilled, iKilledTribe, iUnitType, iX, iY);
}

//	--------------------------------------------------------------------------------
/// A city changed hands or was destroyed
void CvSiegeLog::City(PlayerTypes eOld, PlayerTypes eNew, int iCityID, int iX, int iY, int iPopulation)
{
	if(!IsOn())
		return;
	FILogFile* pLog = GetFile();
	if(pLog != NULL)
		pLog->Msg("%d,C,%d,%d,%d,%d,%d,%d", GC.getGame().getGameTurn(), (int)eOld, (int)eNew, iCityID, iX, iY, iPopulation);
}
