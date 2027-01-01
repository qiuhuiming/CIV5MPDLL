/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.  
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software 
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.  
	All other marks and trademarks are the property of their respective owners.  
	All rights reserved. 
	------------------------------------------------------------------------------------------------------- */
#include "CvGameCoreDLLPCH.h"
#include "ICvDLLUserInterface.h"
#include "CvGameCoreUtils.h"
#include "CvMinorCivAI.h"
#include "CvDiplomacyAI.h"
#include "CvEconomicAI.h"
#include "CvMilitaryAI.h"
#include "CvNationalMilitaryDispatcher.h"
#include "CvUnitShares.h"
#include "SPMilitaryPlan.h"
#include "SPFrontline.h"
#include "CvTacticalAI.h"
#include "CvGrandStrategyAI.h"
#include "CvCitySpecializationAI.h"
#include "CvBarbarianTribes.h"
#include "CvSiegeLog.h"
#include "Fireworks/FVariableSystem.h"
#include "cvStopWatch.h"

// must be included after all other headers
#include "LintFree.h"

CvMilitaryAIStrategyXMLEntry::CvMilitaryAIStrategyXMLEntry(void):
	m_piPlayerFlavorValue(NULL),
	m_piCityFlavorValue(NULL),
	m_iWeightThreshold(0),
	m_piPersonalityFlavorThresholdMod(NULL),
	m_bNoMinorCivs(false),
	m_bOnlyMinorCivs(false),
	m_bUpdateCitySpecializations(false),
	m_bNoLaborPowerTraining(false),
	m_iTechPrereq(NO_TECH),
	m_iTechObsolete(NO_TECH),
	m_iMinimumNumTurnsExecuted(0),
	m_iCheckTriggerTurnCount(0),
	m_iFirstTurnExecuted(0),
	m_eAdvisor(NO_ADVISOR_TYPE),
	m_iAdvisorCounselImportance(1)
{
}
//------------------------------------------------------------------------------
CvMilitaryAIStrategyXMLEntry::~CvMilitaryAIStrategyXMLEntry(void)
{
	SAFE_DELETE_ARRAY(m_piPlayerFlavorValue);
	SAFE_DELETE_ARRAY(m_piCityFlavorValue);
	SAFE_DELETE_ARRAY(m_piPersonalityFlavorThresholdMod);
}
//------------------------------------------------------------------------------
bool CvMilitaryAIStrategyXMLEntry::CacheResults(Database::Results& kResults, CvDatabaseUtility& kUtility)
{
	if(!CvBaseInfo::CacheResults(kResults, kUtility))
		return false;

	//Basic Properties
	m_bNoMinorCivs				 = kResults.GetBool("NoMinorCivs");
	m_bOnlyMinorCivs		     = kResults.GetBool("OnlyMinorCivs");
	m_bUpdateCitySpecializations = kResults.GetBool("UpdateCitySpecializations");
	m_bNoLaborPowerTraining		 = kResults.GetBool("NoLaborPowerTraining");
	m_iCheckTriggerTurnCount	 = kResults.GetInt("CheckTriggerTurnCount");
	m_iFirstTurnExecuted            = kResults.GetInt("FirstTurnExecuted");
	m_iMinimumNumTurnsExecuted	 = kResults.GetInt("MinimumNumTurnsExecuted");
	m_iWeightThreshold			 = kResults.GetInt("WeightThreshold");

	const char* strAdvisor = kResults.GetText("Advisor");
	m_eAdvisor = NO_ADVISOR_TYPE;
	if(strAdvisor)
	{
		if(strcmp(strAdvisor, "MILITARY") == 0)
		{
			m_eAdvisor = ADVISOR_MILITARY;
		}
		else if(strcmp(strAdvisor, "ECONOMIC") == 0)
		{
			m_eAdvisor = ADVISOR_ECONOMIC;
		}
		else if(strcmp(strAdvisor, "FOREIGN") == 0)
		{
			m_eAdvisor = ADVISOR_FOREIGN;
		}
		else if(strcmp(strAdvisor, "SCIENCE") == 0)
		{
			m_eAdvisor = ADVISOR_SCIENCE;
		}
	}

	m_strAdvisorCounselText = kResults.GetText("AdvisorCounsel");

	//References
	const char* szTextVal = NULL;
	szTextVal = kResults.GetText("TechObsolete");
	m_iTechObsolete = GC.getInfoTypeForString(szTextVal, true);

	szTextVal = kResults.GetText("TechPrereq");
	m_iTechPrereq = GC.getInfoTypeForString(szTextVal, true);

	//Arrays
	const char* szType = GetType();
	kUtility.SetFlavors(m_piPlayerFlavorValue, "AIMilitaryStrategy_Player_Flavors",
	                    "AIMilitaryStrategyType", szType);
	kUtility.SetFlavors(m_piCityFlavorValue, "AIMilitaryStrategy_City_Flavors",
		"AIMilitaryStrategyType", szType);


	kUtility.SetFlavors(m_piPersonalityFlavorThresholdMod,
	                    "AIMilitaryStrategy_PersonalityFlavorThresholdMods",
	                    "AIMilitaryStrategyType", szType);

	return true;
}

/// What player flavors will be added by adopting this Strategy?
int CvMilitaryAIStrategyXMLEntry::GetPlayerFlavorValue(int i) const
{
	FAssertMsg(i < GC.getNumFlavorTypes(), "Index out of bounds");
	FAssertMsg(i > -1, "Index out of bounds");
	return m_piPlayerFlavorValue ? m_piPlayerFlavorValue[i] : -1;
}

/// What city flavors will be added by adopting this Strategy?
int CvMilitaryAIStrategyXMLEntry::GetCityFlavorValue(int i) const
{
	FAssertMsg(i < GC.getNumFlavorTypes(), "Index out of bounds");
	FAssertMsg(i > -1, "Index out of bounds");
	return m_piCityFlavorValue ? m_piCityFlavorValue[i] : -1;
}

/// The amount of weight a Strategy must accumulate to be adopted (if applicable)
int CvMilitaryAIStrategyXMLEntry::GetWeightThreshold() const
{
	return m_iWeightThreshold;
}

/// How do a player's Personality Flavors affect the Threshold for adopting a Strategy? (if applicable)
int CvMilitaryAIStrategyXMLEntry::GetPersonalityFlavorThresholdMod(int i) const
{
	FAssertMsg(i < GC.getNumFlavorTypes(), "Index out of bounds");
	FAssertMsg(i > -1, "Index out of bounds");
	return m_piPersonalityFlavorThresholdMod ? m_piPersonalityFlavorThresholdMod[i] : -1;
}

/// Is this a valid strategy for Minor Civs to use?
bool CvMilitaryAIStrategyXMLEntry::IsNoMinorCivs() const
{
	return m_bNoMinorCivs;
}

/// Are ONLY Minor Civs allowed to use this?
bool CvMilitaryAIStrategyXMLEntry::IsOnlyMinorCivs() const
{
	return m_bOnlyMinorCivs;
}

/// Should we reprioritize city specializations when this strategy goes on or off
bool CvMilitaryAIStrategyXMLEntry::RequiresCitySpecializationUpdate() const
{
	return m_bUpdateCitySpecializations;
}

/// Does a computer train no Labor Power while this strategy is on?
bool CvMilitaryAIStrategyXMLEntry::IsNoLaborPowerTraining() const
{
	return m_bNoLaborPowerTraining;
}

/// Technology prerequisite an AI Player must have to enable this Strategy
int CvMilitaryAIStrategyXMLEntry::GetTechPrereq() const
{
	return m_iTechPrereq;
}

/// Technology that obsoletes this Strategy for an AI Player
int CvMilitaryAIStrategyXMLEntry::GetTechObsolete() const
{
	return m_iTechObsolete;
}

/// Minimum # of turns this AI Strategy must be executed for - don't want the AI starting then stopping Strategies every turn
int CvMilitaryAIStrategyXMLEntry::GetMinimumNumTurnsExecuted() const
{
	return m_iMinimumNumTurnsExecuted;
}

/// Once this Strategy has been adopted, check the Trigger conditions every X turns to see if it's maintained
int CvMilitaryAIStrategyXMLEntry::GetCheckTriggerTurnCount() const
{
	return m_iCheckTriggerTurnCount;
}

/// First turn to check for adoption
int CvMilitaryAIStrategyXMLEntry::GetFirstTurnExecuted() const
{
	return m_iFirstTurnExecuted;
}

AdvisorTypes CvMilitaryAIStrategyXMLEntry::GetAdvisor() const
{
	return m_eAdvisor;
}

const char* CvMilitaryAIStrategyXMLEntry::GetAdvisorCounselText() const
{
	return m_strAdvisorCounselText.c_str();
}

int CvMilitaryAIStrategyXMLEntry::GetAdvisorCounselImportance() const
{
	return m_iAdvisorCounselImportance;
}

//=====================================
// CvMilitaryAIStrategyXMLEntries
//=====================================
/// Constructor
CvMilitaryAIStrategyXMLEntries::CvMilitaryAIStrategyXMLEntries(void)
{

}

/// Destructor
CvMilitaryAIStrategyXMLEntries::~CvMilitaryAIStrategyXMLEntries(void)
{
	DeleteArray();
}

/// Returns vector of AIStrategy entries
std::vector<CvMilitaryAIStrategyXMLEntry*>& CvMilitaryAIStrategyXMLEntries::GetMilitaryAIStrategyEntries()
{
	return m_paAIStrategyEntries;
}

/// Number of defined AIStrategies
int CvMilitaryAIStrategyXMLEntries::GetNumMilitaryAIStrategies()
{
	return m_paAIStrategyEntries.size();
}

/// Clear AIStrategy entries
void CvMilitaryAIStrategyXMLEntries::DeleteArray()
{
	for(std::vector<CvMilitaryAIStrategyXMLEntry*>::iterator it = m_paAIStrategyEntries.begin(); it != m_paAIStrategyEntries.end(); ++it)
	{
		SAFE_DELETE(*it);
	}

	m_paAIStrategyEntries.clear();
}

/// Get a specific entry
_Ret_maybenull_ CvMilitaryAIStrategyXMLEntry* CvMilitaryAIStrategyXMLEntries::GetEntry(int index)
{
	return m_paAIStrategyEntries[index];
}


//=====================================
// CvMilitaryAI
//=====================================

/// Constructor
CvMilitaryAI::CvMilitaryAI():
	m_pabUsingStrategy(NULL),
	m_paiTurnStrategyAdopted(NULL),
	m_aiTempFlavors(NULL),
	m_paeLastTurnWarState(NULL),
	m_paeLastTurnMilitaryThreat(NULL),
	m_paeLastTurnMilitaryStrength(NULL),
	m_paeLastTurnTargetValue(NULL),
	m_iTotalThreatWeight(1),
	m_iNumberOfTimesOpsBuildSkippedOver(0),
	m_eArmyTypeBeingBuilt(NO_ARMY_TYPE)
{
}

/// Destructor
CvMilitaryAI::~CvMilitaryAI(void)
{
	Uninit();
}

/// Initialize
void CvMilitaryAI::Init(CvMilitaryAIStrategyXMLEntries* pAIStrategies, CvPlayer* pPlayer, CvDiplomacyAI* pDiplomacyAI)
{
	// Store off the pointer to the AIStrategies active for this game
	m_pAIStrategies = pAIStrategies;
	m_pPlayer = pPlayer;
	m_pDiplomacyAI = pDiplomacyAI;
	m_kArmies.Init(pPlayer);

	// Initialize arrays
	CvAssertMsg(m_pabUsingStrategy==NULL, "about to leak memory, CvMilitaryAI::m_pabUsingStrategy");
	m_pabUsingStrategy = FNEW(bool[m_pAIStrategies->GetNumMilitaryAIStrategies()], c_eCiv5GameplayDLL, 0);

	CvAssertMsg(m_paiTurnStrategyAdopted==NULL, "about to leak memory, CvMilitaryAI::m_paiTurnStrategyAdopted");
	m_paiTurnStrategyAdopted = FNEW(int[m_pAIStrategies->GetNumMilitaryAIStrategies()], c_eCiv5GameplayDLL, 0);

	CvAssertMsg(m_aiTempFlavors==NULL, "about to leak memory, CvMilitaryAI::m_aiTempFlavors");
	m_aiTempFlavors = FNEW(int[GC.getNumFlavorTypes()], c_eCiv5GameplayDLL, 0);

	CvAssertMsg(m_paeLastTurnWarState==NULL, "about to leak memory, CvMilitaryAI::m_paeLastTurnWarState");
	m_paeLastTurnWarState = FNEW(int[MAX_CIV_PLAYERS], c_eCiv5GameplayDLL, 0);

	CvAssertMsg(m_paeLastTurnMilitaryThreat==NULL, "about to leak memory, CvMilitaryAI::m_paeLastTurnMilitaryThreat");
	m_paeLastTurnMilitaryThreat = FNEW(int[MAX_CIV_PLAYERS], c_eCiv5GameplayDLL, 0);

	CvAssertMsg(m_paeLastTurnMilitaryStrength==NULL, "about to leak memory, CvMilitaryAI::m_paeLastTurnMilitaryStrength");
	m_paeLastTurnMilitaryStrength = FNEW(int[MAX_CIV_PLAYERS], c_eCiv5GameplayDLL, 0);

	CvAssertMsg(m_paeLastTurnTargetValue==NULL, "about to leak memory, CvMilitaryAI::m_paeLastTurnTargetValue");
	m_paeLastTurnTargetValue = FNEW(int[MAX_CIV_PLAYERS], c_eCiv5GameplayDLL, 0);

	Reset();
}

/// Deallocate memory created in initialize
void CvMilitaryAI::Uninit()
{
	SAFE_DELETE_ARRAY(m_pabUsingStrategy);
	SAFE_DELETE_ARRAY(m_paiTurnStrategyAdopted);
	SAFE_DELETE_ARRAY(m_aiTempFlavors);
	SAFE_DELETE_ARRAY(m_paeLastTurnWarState);
	SAFE_DELETE_ARRAY(m_paeLastTurnMilitaryThreat);
	SAFE_DELETE_ARRAY(m_paeLastTurnMilitaryStrength);
	SAFE_DELETE_ARRAY(m_paeLastTurnTargetValue);
}

/// Reset AIStrategy status array to all false
void CvMilitaryAI::Reset()
{
	int iI;

	ResetSPMemory();

	m_iTotalThreatWeight = 1;  // Don't ever assume there is no threat at all
	m_eArmyTypeBeingBuilt = NO_ARMY_TYPE;

	m_iNumLandUnits = 0;
	m_iNumRangedLandUnits = 0;
	m_iNumMobileLandUnits = 0;
	m_iNumAirUnits = 0;
	m_iNumAntiAirUnits = 0;
	m_iNumMeleeLandUnits = 0;
	m_iNumNavalUnits = 0;
	m_iNumLandUnitsInArmies = 0;
	m_iNumNavalUnitsInArmies = 0;
	m_iBarbarianCampCount = 0;
	m_iVisibleBarbarianCount = 0;
	m_iRecommendedMilitarySize = 0;
	m_iMandatoryReserveSize = 0;
	m_iNavyReserve = -1;
	m_eLandDefenseState = NO_DEFENSE_STATE;
	m_eNavalDefenseState = NO_DEFENSE_STATE;
	m_iNumberOfTimesOpsBuildSkippedOver = 0;

	for(iI = 0; iI < m_pAIStrategies->GetNumMilitaryAIStrategies(); iI++)
	{
		m_pabUsingStrategy[iI] = false;
		m_paiTurnStrategyAdopted[iI] = -1;
		m_paeLastTurnWarState[iI] = NO_WAR_STATE_TYPE;
		m_paeLastTurnMilitaryThreat[iI] = NO_THREAT_VALUE;
		m_paeLastTurnMilitaryStrength[iI] = NO_STRENGTH_VALUE;
		m_paeLastTurnTargetValue[iI] = NO_TARGET_VALUE;
	}
}

/// Forget everything the new war AI remembers
void CvMilitaryAI::ResetSPMemory()
{
	for(int i = 0; i < SP_ENEMIES; ++i)
	{
		m_spWarLosses[i].Reset();
		m_spProgress[i].Reset();
		m_spCycles[i].Reset();
	}
	m_spCampaign.Reset();
	m_spBudget.Reset();
	m_bSPTribeNear = false;
	m_iSPTribeNearTurn = -1;
	m_kArmies.Reset();
}

/// Serialization read
void CvMilitaryAI::Read(FDataStream& kStream)
{
	m_iNavyReserve = -1;	// wait for both national commitments before taking replacements
	// Version number to maintain backwards compatibility
	uint uiVersion;
	kStream >> uiVersion;
	MOD_SERIALIZE_INIT_READ(kStream);

	FAssertMsg(m_pAIStrategies != NULL && m_pAIStrategies->GetNumMilitaryAIStrategies() > 0, "Number of AIStrategies to serialize is expected to greater than 0");
	kStream >> m_iTotalThreatWeight;

	int temp;
	kStream >> temp;
	m_eArmyTypeBeingBuilt = (ArmyType)temp;

	kStream >> m_iNumberOfTimesOpsBuildSkippedOver;

	int iNumStrategies;
	kStream >> iNumStrategies;
#ifdef _MSC_VER
#pragma warning ( push )
#pragma warning ( disable : 6011 ) // dereferencing null : no recovery during load, go ahead and crash here.
#endif//_MSC_VER
	ArrayWrapper<bool> wrapm_pabUsingStrategy(iNumStrategies, m_pabUsingStrategy);
#ifdef _MSC_VER
#pragma warning ( pop )
#endif//_MSC_VER
	kStream >> wrapm_pabUsingStrategy;

	ArrayWrapper<int> wrapm_paiTurnStrategyAdopted(iNumStrategies, m_paiTurnStrategyAdopted);
	kStream >> wrapm_paiTurnStrategyAdopted;

	ArrayWrapper<int> wrapm_paeLastTurnWarState(MAX_CIV_PLAYERS, m_paeLastTurnWarState);
	kStream >> wrapm_paeLastTurnWarState;

	ArrayWrapper<int> wrapm_paeLastTurnMilitaryThreat(MAX_CIV_PLAYERS, m_paeLastTurnMilitaryThreat);
	kStream >> wrapm_paeLastTurnMilitaryThreat;

	ArrayWrapper<int> wrapm_paeLastTurnMilitaryStrength(MAX_CIV_PLAYERS, m_paeLastTurnMilitaryStrength);
	kStream >> wrapm_paeLastTurnMilitaryStrength;

	ArrayWrapper<int> wrapm_paeLastTurnTargetValue(MAX_CIV_PLAYERS, m_paeLastTurnTargetValue);
	kStream >> wrapm_paeLastTurnTargetValue;

	// Older saves have no battle history. Never infer recent losses from
	// the diplomatic totals, which also include transfers of cities.
	for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
	{
		m_spWarLosses[i].Reset();
		if(uiVersion >= 2)
		{
			for(int j = 0; j < SPWarLosses::WINDOW; ++j)
			{
				SPWarLosses::Round& slot = m_spWarLosses[i].rounds[j];
				kStream >> slot.turn;
				kStream >> slot.losses;
				kStream >> slot.kills;
			}
		}
	}

	if(uiVersion >= 3)
		m_spCampaign.Read(kStream);
	else
		m_spCampaign.Reset();

	if(uiVersion >= 4)
	{
		m_spBudget.Read(kStream);
		for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
		{
			SPCampaignProgress& p = m_spProgress[i];
			kStream >> p.peace >> p.stalled >> p.lastGain;
		}
	}
	else
	{
		m_spBudget.Reset();
		for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
			m_spProgress[i].Reset();
	}
	for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
	{
		m_spCycles[i].Reset();
		if(uiVersion >= 5)
			kStream >> m_spCycles[i].paused >> m_spCycles[i].released;
	}

	// The war with the tribes of barbarian kings: the fields of one slot above, in the same order
	SPWarLosses& losses = m_spWarLosses[MAX_MAJOR_CIVS];
	SPCampaignProgress& progress = m_spProgress[MAX_MAJOR_CIVS];
	SPRegroup::Cycle& cycle = m_spCycles[MAX_MAJOR_CIVS];
	losses.Reset();
	progress.Reset();
	cycle.Reset();
	m_bSPTribeNear = false;
	m_iSPTribeNearTurn = -1;
	if(uiVersion >= 6)
	{
		for(int j = 0; j < SPWarLosses::WINDOW; ++j)
			kStream >> losses.rounds[j].turn >> losses.rounds[j].losses >> losses.rounds[j].kills;
		kStream >> progress.peace >> progress.stalled >> progress.lastGain;
		kStream >> cycle.paused >> cycle.released;
	}

	// The field armies. Older saves have none
	if(uiVersion >= 7)
		m_kArmies.Read(kStream);
	else
		m_kArmies.Reset();

	// Saved with the new war AI on, loaded with it off: forget its memory.
	if(!SP_SMART_WAR_AI_ON)
		ResetSPMemory();
}

/// Serialization write
void CvMilitaryAI::Write(FDataStream& kStream)
{
	// Versions 2 to 5 append the memory of the new war AI, version 6 that of its war with the tribes of barbarian kings,
	// version 7 the field armies. With it off the save stays at version 1.
	uint uiVersion = SP_SMART_WAR_AI_ON ? 7 : 1;
	kStream << uiVersion;
	MOD_SERIALIZE_INIT_WRITE(kStream);

	FAssertMsg(GC.getNumMilitaryAIStrategyInfos() > 0, "Number of AIStrategies to serialize is expected to greater than 0");
	kStream << m_iTotalThreatWeight;
	kStream << (int)m_eArmyTypeBeingBuilt;
	kStream << m_iNumberOfTimesOpsBuildSkippedOver;
	kStream << GC.getNumMilitaryAIStrategyInfos();
	kStream << ArrayWrapper<bool>(m_pAIStrategies->GetNumMilitaryAIStrategies(), m_pabUsingStrategy);
	kStream << ArrayWrapper<int>(m_pAIStrategies->GetNumMilitaryAIStrategies(), m_paiTurnStrategyAdopted);
	kStream << ArrayWrapper<int>(MAX_CIV_PLAYERS, m_paeLastTurnWarState);
	kStream << ArrayWrapper<int>(MAX_CIV_PLAYERS, m_paeLastTurnMilitaryThreat);
	kStream << ArrayWrapper<int>(MAX_CIV_PLAYERS, m_paeLastTurnMilitaryStrength);
	kStream << ArrayWrapper<int>(MAX_CIV_PLAYERS, m_paeLastTurnTargetValue);
	if(uiVersion < 2)
		return;

	for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
	{
		for(int j = 0; j < SPWarLosses::WINDOW; ++j)
		{
			const SPWarLosses::Round& slot = m_spWarLosses[i].rounds[j];
			kStream << slot.turn;
			kStream << slot.losses;
			kStream << slot.kills;
		}
	}
	m_spCampaign.Write(kStream);
	m_spBudget.Write(kStream);
	for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
	{
		const SPCampaignProgress& p = m_spProgress[i];
		kStream << p.peace << p.stalled << p.lastGain;
	}
	for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
		kStream << m_spCycles[i].paused << m_spCycles[i].released;

	const SPWarLosses& losses = m_spWarLosses[MAX_MAJOR_CIVS];
	for(int j = 0; j < SPWarLosses::WINDOW; ++j)
		kStream << losses.rounds[j].turn << losses.rounds[j].losses << losses.rounds[j].kills;
	const SPCampaignProgress& progress = m_spProgress[MAX_MAJOR_CIVS];
	kStream << progress.peace << progress.stalled << progress.lastGain;
	const SPRegroup::Cycle& cycle = m_spCycles[MAX_MAJOR_CIVS];
	kStream << cycle.paused << cycle.released;

	m_kArmies.Write(kStream);
}

/// Returns the Player object the Strategies are associated with
CvPlayer* CvMilitaryAI::GetPlayer()
{
	return m_pPlayer;
}

/// Returns AIStrategies object stored in this class
CvMilitaryAIStrategyXMLEntries* CvMilitaryAI::GetMilitaryAIStrategies()
{
	return m_pAIStrategies;
}

/// Returns whether or not a player has adopted this Strategy
bool CvMilitaryAI::IsUsingStrategy(MilitaryAIStrategyTypes eStrategy)
{
	return m_pabUsingStrategy[(int) eStrategy];
}

/// Signifies that eStrategy is now being utilized by this AI Player
void CvMilitaryAI::SetUsingStrategy(MilitaryAIStrategyTypes eStrategy, bool bValue)
{
	if(m_pabUsingStrategy[eStrategy] != bValue)
	{
		m_pabUsingStrategy[eStrategy] = bValue;

		if(bValue)
		{
			SetTurnStrategyAdopted(eStrategy, GC.getGame().getGameTurn());
		}
		else
		{
			SetTurnStrategyAdopted(eStrategy, -1);
		}

		LogStrategy(eStrategy, bValue);
	}
}

/// Returns the turn on which a Strategy was adopted (-1 if it hasn't been)
int CvMilitaryAI::GetTurnStrategyAdopted(MilitaryAIStrategyTypes eStrategy)
{
	return m_paiTurnStrategyAdopted[(int) eStrategy];
}

/// Sets the turn number eStrategy was most recently adopted
void CvMilitaryAI::SetTurnStrategyAdopted(MilitaryAIStrategyTypes eStrategy, int iValue)
{
	if(m_paiTurnStrategyAdopted[(int) eStrategy] != iValue)
	{
		m_paiTurnStrategyAdopted[(int) eStrategy] = iValue;
	}
}

enum SPLandRole { SP_OTHER, SP_LINE, SP_MOBILE, SP_RANGED, SP_ANTIAIR };

static SPLandRole GetSPLandRole(CvUnit& unit, int armor)
{
	// The design role survives temporary AI assignments made by SP scripts.
	const CvUnitEntry& info = unit.getUnitInfo();
	const int role = info.GetDefaultUnitAIType();
	if(role == UNITAI_EXPLORE || role == UNITAI_MISSILE_AIR)
		return SP_OTHER;
	// Flak also has a ground attack. Embarking can temporarily disable interception.
	if(unit.GetAirInterceptRange() > 0 && unit.GetNumInterceptions() > 0 && unit.getInterceptChance() > 0)
		return SP_ANTIAIR;
	if(role == UNITAI_FAST_ATTACK || (role == UNITAI_ATTACK && info.GetUnitAIType(UNITAI_FAST_ATTACK)) ||
		(armor >= 0 && info.GetUnitCombatType() == armor))
		return SP_MOBILE;
	if(role != UNITAI_COUNTER && unit.IsCanAttackRanged())
		return SP_RANGED;
	return SP_LINE;
}

static bool IsNearSPCity(const CvPlayer& player, int x, int y, int range)
{
	int loop;
	for(const CvCity* city = player.firstCity(&loop); city; city = player.nextCity(&loop))
		if(plotDistance(city->getX(), city->getY(), x, y) <= range)
			return true;
	return false;
}

// A barbarian king who can reach our cities is a front of his own. Count only
// the units in sight and the cities that we have seen: the list of the tribes
// itself tells where every king is.
static void PlanSPTribes(const CvPlayer& player, SPMilitaryPlan& plan, int armor)
{
	const std::vector<CvBarbarianTribes::Tribe>& tribes = CvBarbarianTribes::GetTribes();
	if(tribes.empty())
		return;

	// For each tribe
	std::vector<bool> inReach(tribes.size(), false);
	std::vector<int> mobile(tribes.size(), 0);
	std::vector<int> ranged(tribes.size(), 0);
	const TeamTypes team = player.getTeam();
	const int range = GC.getSP_ARMY_TRIBE_FRONT_RANGE();
	CvPlayer& barbarians = GET_PLAYER(BARBARIAN_PLAYER);
	int loop;
	for(CvUnit* unit = barbarians.firstUnit(&loop); unit; unit = barbarians.nextUnit(&loop))
	{
		const int king = unit->GetBarbarianTribe();
		if(king < 0 || !unit->plot() || !unit->plot()->isVisible(team, false) || unit->isInvisible(team, false))
			continue;
		size_t i = 0;
		while(i < tribes.size() && tribes[i].iKing != king)
			++i;
		if(i == tribes.size())
			continue;
		if(!inReach[i] && unit->IsCombatUnit())
			inReach[i] = IsNearSPCity(player, unit->getX(), unit->getY(), range);
		if(unit->getDomainType() != DOMAIN_LAND)
			continue;
		const SPLandRole role = GetSPLandRole(*unit, armor);
		if(role == SP_MOBILE)
			++mobile[i];
		else if(role == SP_RANGED)
			++ranged[i];
	}
	for(size_t i = 0; i < tribes.size(); ++i)
	{
		const std::vector<CvCity*> cities = CvBarbarianTribes::GetBases(tribes[i]);
		for(size_t j = 0; j < cities.size() && !inReach[i]; ++j)
			inReach[i] = cities[j]->isRevealed(team, false) &&
				IsNearSPCity(player, cities[j]->getX(), cities[j]->getY(), range);
		if(!inReach[i])
			continue;
		++plan.fronts;
		plan.visibleMobile += mobile[i];
		plan.visibleRanged += ranged[i];
		plan.opponentBonus = max(plan.opponentBonus, 2);
	}
}

// Collect one snapshot before purchases and operations. Read cached diplomacy
// estimates for known rivals and only inspect enemy formations in sight.
static void PlanSPLandForces(CvPlayer& player, SPMilitaryPlan& plan)
{
	CvDiplomacyAI& diplo = *player.GetDiplomacyAI();
	CvTeam& team = GET_TEAM(player.getTeam());
	const int armor = GC.getInfoTypeForString("UNITCOMBAT_ARMOR", true);
	const int elapsed = GC.getGame().getElapsedGameTurns();
	const int recoveryTurns = max(1, GC.getGame().getGameSpeedInfo().getPeaceDealDuration() / 2);
	bool preparing = false;
	bool recovering = false;
	for(int i = 0; i < MAX_MAJOR_CIVS; ++i)
	{
		const PlayerTypes other = (PlayerTypes)i;
		if(other == player.GetID() || !diplo.IsPlayerValid(other))
			continue;
		CvPlayer& rival = GET_PLAYER(other);
		const TeamTypes otherTeam = rival.getTeam();
		const bool close = player.GetProximityToPlayer(other) >= PLAYER_PROXIMITY_CLOSE;
		const bool atWar = team.isAtWar(otherTeam);
		if(!atWar)
		{
			const int peace = team.GetTurnMadePeaceTreatyWithTeam(otherTeam);
			if(peace >= 0 && elapsed >= peace && elapsed - peace < recoveryTurns)
				recovering = true;
			if(close)
				plan.nearbyThreat = max(plan.nearbyThreat, (int)diplo.GetMilitaryThreat(other) - (int)THREAT_MINOR);

			// A guarded approach or a stale preparation goal alone is not an attack.
			if(team.isForcePeace(otherTeam))
				continue;
			const MajorCivApproachTypes approach = diplo.GetMajorCivApproach(other, false);
			const bool intent = approach == MAJOR_CIV_APPROACH_WAR ||
				(approach == MAJOR_CIV_APPROACH_DECEPTIVE && diplo.IsGoingForWorldConquest());
			if(!diplo.IsMusteringForAttack(other) && !(diplo.GetWarGoal(other) == WAR_GOAL_PREPARE && intent))
				continue;
			preparing = true;
		}
		else
		{
			++plan.fronts;
			const WarStateTypes state = diplo.GetWarState(other);
			if(state == WAR_STATE_DEFENSIVE || state == WAR_STATE_NEARLY_DEFEATED)
				plan.fallingBack = true;
			if(diplo.GetWarDamageLevel(other) >= WAR_DAMAGE_LEVEL_MAJOR)
				plan.heavyLosses = true;

			int loop;
			for(CvUnit* unit = rival.firstUnit(&loop); unit; unit = rival.nextUnit(&loop))
			{
				if(unit->getDomainType() != DOMAIN_LAND || !unit->plot() ||
					!unit->plot()->isVisible(player.getTeam(), false) || unit->isInvisible(player.getTeam(), false))
					continue;
				const SPLandRole role = GetSPLandRole(*unit, armor);
				if(role == SP_MOBILE)
					++plan.visibleMobile;
				else if(role == SP_RANGED)
					++plan.visibleRanged;
			}
		}
		// A distant opponent needs less land mass than a neighbouring one.
		const int bonus = (close ? 2 : 0) + (diplo.GetPlayerMilitaryStrengthComparedToUs(other) >= STRENGTH_STRONG ? 3 : 0);
		plan.opponentBonus = max(plan.opponentBonus, bonus);
	}
	PlanSPTribes(player, plan, armor);

	plan.SelectPhase(preparing, recovering);
	int loop;
	for(CvCity* city = player.firstCity(&loop); city; city = player.nextCity(&loop))
	{
		if(city->getThreatValue() > 0)
			++plan.threatenedCities;
	}
	plan.era = (int)player.GetCurrentEra();
	plan.production = player.calculateTotalYield(YIELD_PRODUCTION);
	plan.income = player.calculateGoldRate() - player.GetEconomicAidExpensePerTurn();
	plan.gold = player.GetTreasury()->GetGold();
	const int manpower = GC.getInfoTypeForString("RESOURCE_MANPOWER", true);
	plan.manpower = manpower >= 0 ? player.getNumResourceAvailable((ResourceTypes)manpower, true) : 1;
#if defined(MOD_TROOPS_AND_CROPS_FOR_SP)
	plan.limitedTroops = MOD_TROOPS_AND_CROPS_FOR_SP && !GC.getGame().isOption(GAMEOPTION_SP_CORPS_MODE_DISABLE);
	if(plan.limitedTroops)
	{
		plan.freeTroops = player.GetDomainTroopsActive();
		plan.totalTroops = player.GetDomainTroopsTotal();
	}
#endif
}

// The place of an enemy in the memory of our wars, or -1. All tribes of
// barbarian kings share the last one, which is also the player number of a
// city-state: never index that memory with a player number.
static int SPSlot(PlayerTypes enemy)
{
	if(enemy == BARBARIAN_PLAYER)
		return MAX_MAJOR_CIVS;
	return enemy >= 0 && enemy < MAX_MAJOR_CIVS ? (int)enemy : -1;
}

// And the other way round, for loops over all places.
static PlayerTypes SPEnemy(int slot)
{
	return slot == MAX_MAJOR_CIVS ? BARBARIAN_PLAYER : (PlayerTypes)slot;
}

// The casualty hook runs for both human and AI players, and during
// another player's turn. A common elapsed-turn clock keeps both sides aligned.
// The war with the tribes lasts as long as there is one. Diplomacy knows
// nothing of it: never ask the diplomacy AI about the barbarian player.
static bool SPActiveWar(CvPlayer& self, PlayerTypes enemy)
{
	if(!SP_SMART_WAR_AI_ON || !self.isMajorCiv() || self.isHuman())
		return false;
	if(enemy == BARBARIAN_PLAYER ? CvBarbarianTribes::GetTribes().empty() :
		(enemy < 0 || enemy >= MAX_MAJOR_CIVS || enemy == self.GetID() || !GET_PLAYER(enemy).isAlive()))
		return false;
	return GET_TEAM(self.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam());
}

void CvMilitaryAI::RecordSPCombat(PlayerTypes enemy, bool lost)
{
	if(SPActiveWar(*m_pPlayer, enemy))
		m_spWarLosses[SPSlot(enemy)].Record(GC.getGame().getElapsedGameTurns(), lost);
}

SPWarLosses::Totals CvMilitaryAI::RecentSPCombat(PlayerTypes enemy) const
{
	if(!SPActiveWar(*m_pPlayer, enemy))
		return SPWarLosses::Totals();

	const CvTeam& team = GET_TEAM(m_pPlayer->getTeam());
	return m_spWarLosses[SPSlot(enemy)].Recent(GC.getGame().getElapsedGameTurns(),
		team.GetTurnMadePeaceTreatyWithTeam(GET_PLAYER(enemy).getTeam()));
}

int CvMilitaryAI::GetSPWarPressure(PlayerTypes enemy) const
{
	return RecentSPCombat(enemy).Pressure(m_pPlayer->getNumCities());
}

int CvMilitaryAI::GetSPRecentLosses(PlayerTypes enemy) const
{
	return RecentSPCombat(enemy).losses;
}

void CvMilitaryAI::RecordSPCityChange(int plotIndex, bool gained, bool conquest)
{
	if(SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv() && !m_pPlayer->isHuman())
		m_spCampaign.Transfer(plotIndex, GC.getGame().getElapsedGameTurns(), gained, conquest);
}

int CvMilitaryAI::GetSPReversals(int plotIndex) const
{
	return m_spCampaign.Reversals(plotIndex, GC.getGame().getElapsedGameTurns());
}

int CvMilitaryAI::GetSPLossAge(int plotIndex) const
{
	return m_spCampaign.LossAge(plotIndex, GC.getGame().getElapsedGameTurns());
}

void CvMilitaryAI::RecordSPRecruit(CvUnit& unit, bool paid)
{
	if(!SP_SMART_WAR_AI_ON || !m_pPlayer->isMajorCiv() || m_pPlayer->isHuman() ||
		unit.getOwner() != m_pPlayer->GetID() || unit.IsCheat() || unit.isDelayedDeath() || unit.IsDead())
		return;
	const CvUnitEntry& info = unit.getUnitInfo();
	if(info.GetCombat() > 0 || info.GetRangedCombat() > 0)
		m_spBudget.Credit(GC.getGame().getElapsedGameTurns(), paid);
}

int CvMilitaryAI::GetSPBudgetPressure(PlayerTypes enemy) const
{
	const SPWarLosses::Totals t = RecentSPCombat(enemy);
	return m_spBudget.Pressure(GC.getGame().getElapsedGameTurns(), t.losses, t.kills, t.losingTurns, t.latest);
}

int CvMilitaryAI::GetSPStalemate(PlayerTypes enemy) const
{
	if(!SPActiveWar(*m_pPlayer, enemy))
		return 0;
	const SPCampaignProgress& progress = m_spProgress[SPSlot(enemy)];
	const int treaty = GET_TEAM(m_pPlayer->getTeam()).GetTurnMadePeaceTreatyWithTeam(GET_PLAYER(enemy).getTeam());
	return progress.peace == treaty ? progress.stalled : 0;
}

// Keep the same decision across planning, dispatch and final orders.
// A new treaty invalidates the previous war even before the next update.
bool CvMilitaryAI::IsSPRebuilding(PlayerTypes enemy) const
{
	const int now = GC.getGame().getElapsedGameTurns();
	const int slot = SPSlot(enemy);
	if(slot < 0 || m_spBudget.lastUpdate != now)
		return false;
	const SPRegroup::Cycle& cycle = m_spCycles[slot];
	return (cycle.paused >= 0 || cycle.Resuming(now)) && SPActiveWar(*m_pPlayer, enemy) &&
		m_spProgress[slot].peace == GET_TEAM(m_pPlayer->getTeam()).GetTurnMadePeaceTreatyWithTeam(GET_PLAYER(enemy).getTeam());
}

bool CvMilitaryAI::IsSPResuming(PlayerTypes enemy) const
{
	return IsSPRebuilding(enemy) && m_spCycles[SPSlot(enemy)].paused < 0;
}

bool CvMilitaryAI::ShouldSPRegroup(PlayerTypes enemy) const
{
	return IsSPRebuilding(enemy) && m_spCycles[SPSlot(enemy)].paused >= 0;
}

// Does a barbarian king's tribe that we know of stand near our cities? The
// same test that makes it a front of the army plan (PlanSPTribes), worked out
// when it is first asked in a turn: a tribe somewhere in the fog is no war.
bool CvMilitaryAI::IsSPTribeNear()
{
	const int now = GC.getGame().getElapsedGameTurns();
	if(m_iSPTribeNearTurn != now)
	{
		SPMilitaryPlan plan = {};
		PlanSPTribes(*m_pPlayer, plan, -1);
		m_bSPTribeNear = plan.fronts > 0;
		m_iSPTribeNearTurn = now;
	}
	return m_bSPTribeNear;
}

int CvMilitaryAI::GetSPFrontStretch(CvPlot* target) const
{
	if(!target || !target->isVisible(m_pPlayer->getTeam(), false) || target->getOwner() == m_pPlayer->GetID())
		return 0;
	const int now = GC.getGame().getGameTurn();
	int index;
	int distance = 99;
	bool sameArea = false;
	for(CvCity* city = m_pPlayer->firstCity(&index); city; city = m_pPlayer->nextCity(&index))
	{
		// A recently occupied city is not yet a supply base.
		if(city->IsRazing() || city->IsResistance() ||
			(city->getOriginalOwner() != m_pPlayer->GetID() && now - city->getGameTurnAcquired() < 4))
			continue;
		const int d = plotDistance(city->getX(), city->getY(), target->getX(), target->getY());
		if(d <= 3)
			return 0;
		if(d < distance || (d == distance && city->getArea() == target->getArea()))
		{
			distance = d;
			sameArea = city->getArea() == target->getArea();
		}
	}
	int support = 0;
	for(int dx = -2; dx <= 2 && support < 3; ++dx)
	{
		for(int dy = -2; dy <= 2 && support < 3; ++dy)
		{
			CvPlot* nearby = plotXYWithRangeCheck(target->getX(), target->getY(), dx, dy, 2);
			if(!nearby || nearby == target || !nearby->isVisible(m_pPlayer->getTeam(), false))
				continue;
			for(int i = 0; i < nearby->getNumUnits(); ++i)
			{
				CvUnit* unit = nearby->getUnitByIndex(i);
				if(unit && unit->getOwner() == m_pPlayer->GetID() && !unit->isDelayedDeath() &&
					!unit->isEmbarked() && !unit->IsCheat() && unit->IsCanDefend() &&
					unit->GetCurrHitPoints() * 2 >= unit->GetMaxHitPoints())
				{
					++support;
					break;
				}
			}
		}
	}
	CvCity* objective = target->getPlotCity();
	return SPCampaignProgress::Stretch(distance, support, !sameArea,
		objective && objective->getOriginalOwner() == m_pPlayer->GetID());
}

void CvMilitaryAI::UpdateSPBudget(const SPMilitaryPlan& plan)
{
	const int now = GC.getGame().getElapsedGameTurns();
	SPReplacementBudget& b = m_spBudget;
	if(b.lastUpdate == now)
		return;
	b.lastUpdate = now;
	b.cities = m_pPlayer->getNumCities();
	b.fronts = plan.fronts;
	// Baseline city threat is often positive even at peace.
	b.emergency = plan.fallingBack || (plan.fronts > 0 && plan.heavyLosses);
	b.shortage = plan.manpower <= 0 || (plan.limitedTroops && plan.freeTroops <= 0) ||
		(plan.fronts > 0 && m_pPlayer->GetUnitProductionMaintenanceMod() < 0) ||
		(plan.income < 0 && plan.gold / 5 < -plan.income);
	b.target = m_iRecommendedMilitarySize;
	b.regular = b.marked = b.land = b.line = b.guns = b.navy = b.air = 0;
	const int armor = GC.getInfoTypeForString("UNITCOMBAT_ARMOR", true);
	int index;
	for(CvUnit* u = m_pPlayer->firstUnit(&index); u; u = m_pPlayer->nextUnit(&index))
	{
		if(u->isDelayedDeath() || (u->getUnitInfo().GetCombat() <= 0 && u->getUnitInfo().GetRangedCombat() <= 0))
			continue;
		if(u->IsCheat())
		{
			++b.marked;
			continue;
		}
		++b.regular;
		if(u->getDomainType() == DOMAIN_LAND)
		{
			const SPLandRole role = GetSPLandRole(*u, armor);
			if(role != SP_OTHER)
				++b.land;
			if(role == SP_LINE)
				++b.line;
			if(role == SP_RANGED)
				++b.guns;
		}
		else if(u->getDomainType() == DOMAIN_SEA)
			++b.navy;
		else if(u->getDomainType() == DOMAIN_AIR)
			++b.air;
	}

	bool secured[SP_ENEMIES] = {};
	for(CvCity* city = m_pPlayer->firstCity(&index); city; city = m_pPlayer->nextCity(&index))
	{
		const int old = SPSlot(city->getPreviousOwner());
		if(old >= 0 && !city->IsRazing() &&
			GC.getGame().getGameTurn() - city->getGameTurnAcquired() == 3)
			secured[old] = true;
	}
	const SPReplacementBudget::Production replenished = b.Recent(now);
	FILogFile* regroup = GC.getLogging() && GC.getAILogging() && b.fronts > 0 ?
		LOGFILEMGR.GetLog("SPRegroup.csv", FILogFile::kDontTimeStamp) : NULL;
	const int gap = b.Gap(GetSPWarDemand(), now);
	for(int i = 0; i < SP_ENEMIES; ++i)
	{
		const PlayerTypes enemy = SPEnemy(i);
		SPCampaignProgress& progress = m_spProgress[i];
		SPRegroup::Cycle& cycle = m_spCycles[i];
		if(!SPActiveWar(*m_pPlayer, enemy))
		{
			progress.Reset();
			cycle.Reset();
			continue;
		}
		const SPWarLosses::Totals t = RecentSPCombat(enemy);
		const int pressure = GetSPBudgetPressure(enemy);
		const int peace = GET_TEAM(m_pPlayer->getTeam()).GetTurnMadePeaceTreatyWithTeam(GET_PLAYER(enemy).getTeam());
		if(progress.peace != peace)
			cycle.Reset();
		progress.Update(now, peace, secured[i], pressure, t.losses, t.kills, t.latest);

		// Only a war in its first two turns is judged by its age. The one with
		// the barbarians is as old as the game.
		const int turns = enemy == BARBARIAN_PLAYER ? now : m_pPlayer->GetDiplomacyAI()->GetPlayerNumTurnsAtWar(enemy);
		const SPRegroup::Reason risk = SPRegroup::Assess(t, pressure, progress.stalled, b, gap, turns);
		const bool advanced = m_pPlayer->GetTacticalAI()->SPAdvancedAgainst(enemy);
		const bool favorable = SPRegroup::TradingUp(t, b, gap);
		const bool collapse = SPRegroup::Collapsing(t, b, pressure, gap);
		const SPRegroup::Reason reason = cycle.Update(now, risk, advanced || favorable, collapse);
		if(GC.getLogging() && GC.getAILogging())
		{
			FILogFile* log = LOGFILEMGR.GetLog("SPBudget.csv", FILogFile::kDontTimeStamp);
			// Turn, player, enemy, trained, paid, regular, marked, share,
			// deaths, kills, pressure, stalled turns, secured, fronts.
			log->Msg("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
				GC.getGame().getGameTurn(), m_pPlayer->GetID(), (int)enemy, replenished.trained, replenished.bought,
				b.regular, b.marked, b.Allowance(now), t.losses, t.kills, pressure, progress.stalled,
				(int)secured[i], b.fronts);
		}
		if(regroup)
		{
			// Keep the original schema for cross-build comparisons.
			regroup->Msg("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
				GC.getGame().getGameTurn(), m_pPlayer->GetID(), (int)enemy, (int)SPRegroup::Paused(reason),
				(int)reason, progress.stalled, t.losses, t.kills, t.losingTurns, t.latest, pressure,
				gap, b.land, b.line, b.target, turns);
			// Turn, player, enemy, raw risk, decision, rest age, restart age,
			// observed siege progress, favorable trade, collapse. Inactive ages are -1.
			LOGFILEMGR.GetLog("SPRestart.csv", FILogFile::kDontTimeStamp)->Msg(
				"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", GC.getGame().getGameTurn(), m_pPlayer->GetID(), (int)enemy,
				(int)risk, (int)reason, cycle.paused < 0 ? -1 : now - cycle.paused,
				cycle.released < 0 ? -1 : now - cycle.released, (int)advanced, (int)favorable, (int)collapse);
		}
	}
}

SPReplacementBudget::WarDemand CvMilitaryAI::GetSPWarDemand() const
{
	SPReplacementBudget::WarDemand demand = {};
	if(m_spBudget.fronts > 0)
	{
		const int now = GC.getGame().getElapsedGameTurns();
		for(int i = 0; i < SP_ENEMIES; ++i)
		{
			const SPWarLosses::Totals t = RecentSPCombat(SPEnemy(i));
			demand.losses += t.losses;
			if(t.losingTurns >= 2 && t.latest <= 1)
				demand.sustained = true;
			const int pressure = m_spBudget.Pressure(now, t.losses, t.kills, t.losingTurns, t.latest);
			demand.pressure = max(demand.pressure, pressure);
		}
	}
	return demand;
}

// Match deployed roles, especially SP flak with counter or ranged AI.
// The machine gun has a nominal intercept range but no anti-air promotion.
static SPReplacementBudget::Role SPBuildRole(const CvUnitEntry& info)
{
	typedef SPReplacementBudget Budget;
	if(info.GetDomainType() == DOMAIN_SEA)
		return Budget::SHIP;
	if(info.GetDomainType() == DOMAIN_AIR)
		return Budget::PLANE;
	if(info.GetDomainType() != DOMAIN_LAND)
		return Budget::OTHER_LAND;
	if(info.GetAirInterceptRange() > 0)
	{
		const int aa = GC.getInfoTypeForString("PROMOTION_ANTI_AIR", true);
		if(aa >= 0 && info.GetFreePromotions(aa))
			return Budget::OTHER_LAND;
	}
	const int role = info.GetDefaultUnitAIType();
	if(role == UNITAI_FAST_ATTACK || (role == UNITAI_ATTACK && info.GetUnitAIType(UNITAI_FAST_ATTACK)))
		return Budget::MOBILE;
	if(role != UNITAI_COUNTER && info.GetRange() > 0 && info.GetRangedCombat() > 0)
		return Budget::GUNS;
	return Budget::LINE;
}

int CvMilitaryAI::GetSPBuildPercent(UnitTypes type, bool threatened, const CvCity& city) const
{
	const CvUnitEntry* info = GC.getUnitInfo(type);
	if(!info || (info->GetCombat() <= 0 && info->GetRangedCombat() <= 0) ||
		info->GetDefaultUnitAIType() == UNITAI_EXPLORE || info->GetDefaultUnitAIType() == UNITAI_MISSILE_AIR)
		return 100;
	if(m_pPlayer->getNumUnits() >= min(1000, 25 * m_pPlayer->getNumCities()))
		return 0;
	typedef SPReplacementBudget Budget;
	const Budget::WarDemand war = GetSPWarDemand();
	const Budget::Role category = SPBuildRole(*info);
	const int pct = m_spBudget.Weight(category, threatened, war.pressure);
	const int now = GC.getGame().getElapsedGameTurns();
	if(category != Budget::LINE && category != Budget::GUNS)
		return pct;
	const Budget::Role priority = m_spBudget.Priority(war, now);
	if(priority == category)
		return m_spBudget.RecoveryWeight(pct, city.getProductionTurnsLeft(type, 0), m_spBudget.Gap(war, now));
	if(priority == Budget::OTHER_LAND && SPRegroup::MissingArm(m_spBudget) == category)
	{
		for(int i = 0; i < SP_ENEMIES; ++i)
			if(IsSPRebuilding(SPEnemy(i)))
				return m_spBudget.RecoveryWeight(pct, city.getProductionTurnsLeft(type, 0), 0);
	}
	return pct;
}

// Existing emergency/operation purchases have first call on the treasury.
// Try one ordinary, fully paid city purchase for a sustained net shortfall.
void CvMilitaryAI::RebuildSPArmy(const SPMilitaryPlan& plan)
{
	typedef SPReplacementBudget Budget;
	const int now = GC.getGame().getElapsedGameTurns();
	const Budget::WarDemand war = GetSPWarDemand();
	const Budget::Production prior = m_spBudget.Recent(now);
	const int gap = m_spBudget.Gap(war, now);
	const Budget::Role role = m_spBudget.Priority(war, now);
	const int gold = m_pPlayer->GetTreasury()->GetGold();
	const bool allowed = m_spBudget.CanRush(war, now) &&
		m_pPlayer->getNumUnits() < min(1000, 25 * m_pPlayer->getNumCities()) &&
		(!plan.limitedTroops || plan.freeTroops > 1) && plan.manpower > 1 && gold > 0;

	int cityID = -1;
	UnitTypes choice = NO_UNIT;
	int price = 0;
	if(allowed)
	{
		// Use an established training base with space for a land unit.
		// Avoid diverting an operation slot or reinforcing a city about
		// to fall. Ties keep the player's deterministic city-list order.
		int loop;
		int best = -1;
		CvCity* base = NULL;
		for(CvCity* city = m_pPlayer->firstCity(&loop); city; city = m_pPlayer->nextCity(&loop))
		{
			if(city->IsResistance() || city->IsRazing() || city->IsBuildingUnitForOperation() ||
				city->getDamage() > 0 || city->plot()->getNumDefenders(m_pPlayer->GetID()) >= GC.getCITY_UNIT_LIMIT() ||
				(city->IsPuppet() && !m_pPlayer->GetPlayerTraits()->IsNoAnnexing()))
				continue;
			const int quality = city->getFreeExperience() + city->getDomainFreeExperience(DOMAIN_LAND);
			if(quality <= best)
				continue;
			// A higher-XP city may have no legal recruit. Rank only bases that can deliver.
			std::vector<UnitTypes> types;
			for(int i = 0; i < GC.getNumUnitInfos(); ++i)
			{
				const UnitTypes type = (UnitTypes)i;
				const CvUnitEntry* info = GC.getUnitInfo(type);
				if(!info || info->GetDomainType() != DOMAIN_LAND || info->GetCombat() <= 0 ||
					info->GetProductionCost() <= 0 || info->IsSuicide() || info->GetTrainPopulationConsume() > 0)
					continue;
				const int ai = info->GetDefaultUnitAIType();
				if(ai != UNITAI_ATTACK && ai != UNITAI_DEFENSE && ai != UNITAI_COUNTER &&
					ai != UNITAI_RANGED && ai != UNITAI_CITY_BOMBARD)
					continue;
				if(SPBuildRole(*info) != role || CvUnitShares::IsFull(*m_pPlayer, type))
					continue;
				if((city->GetCityStrategyAI()->GetUnitProductionAI()->GetWeight(type) <= 0 && !CvUnitShares::IsHeldBack(*city, type)) ||
					!city->IsCanPurchase(true, true, type, NO_BUILDING, NO_PROJECT, YIELD_GOLD) ||
					!Budget::Affordable(gold, plan.income, city->GetPurchaseCost(type)))
					continue;
				types.push_back(type);
			}
			if(types.empty())
				continue;
			best = quality;
			base = city;
			cityID = city->GetID();
			choice = CvUnitShares::Choose(*city, types);
			price = city->GetPurchaseCost(choice);
		}
		if(base && m_pPlayer->GetEconomicAI()->CanWithdrawMoneyForPurchase(
			PURCHASE_TYPE_UNIT, price, GC.getAI_GOLD_PRIORITY_UNIT()))
			base->Purchase(choice, NO_BUILDING, NO_PROJECT, YIELD_GOLD);
	}
	if(GC.getLogging() && GC.getAILogging())
	{
		FILogFile* log = LOGFILEMGR.GetLog("SPRecovery.csv", FILogFile::kDontTimeStamp);
		// Turn, player, fronts, land, target, line, guns, recent losses, trained, paid,
		// gap, pressure, priority (0 none/1 line/2 guns), rush allowed, city, unit,
		// quoted price, treasury before/after, new city purchase credit.
		log->Msg("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
			GC.getGame().getGameTurn(), m_pPlayer->GetID(), plan.fronts, m_spBudget.land, m_spBudget.target,
			m_spBudget.line, m_spBudget.guns, war.losses, prior.trained, prior.bought, gap, war.pressure,
			role == Budget::LINE ? 1 : role == Budget::GUNS ? 2 : 0, (int)allowed, cityID, (int)choice, price,
			gold, m_pPlayer->GetTreasury()->GetGold(), m_spBudget.Recent(now).bought - prior.bought);
	}
}

/// Process through all the military activities for a player's turn
void CvMilitaryAI::DoTurn()
{
	AI_PERF_FORMAT("AI-perf.csv", ("MilitaryAI DoTurn, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	ScanForBarbarians();
	UpdateThreats();
	UpdateWars();
	UpdateBaseData();

	SPMilitaryPlan plan = {};
	plan.rawTarget = m_iRecommendedMilitarySize;
	const bool bSmartWar = SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv() && !m_pPlayer->isHuman();
	if(bSmartWar)
	{
		PlanSPLandForces(*m_pPlayer, plan);
		m_iRecommendedMilitarySize = plan.Target(m_iMandatoryReserveSize, m_iNumLandUnits, m_pPlayer->getNumCities());
		UpdateSPBudget(plan);
	}
	const int iNavySize = UpdateDefenseState();
	UpdateMilitaryStrategies(plan);

	if(!m_pPlayer->isHuman())
	{
		UpdateOperations(iNavySize);
		MakeEmergencyPurchases();
		MakeOffensivePurchases();
		if(bSmartWar && plan.fronts > 0)
			RebuildSPArmy(plan);
		RequestImprovements();
		DisbandObsoleteUnits();
	}

	LogMilitaryStatus(plan);

	if(GetArmyBeingBuilt() != NO_ARMY_TYPE)
	{
		LogAvailableForces();
	}
}

/// Requests for sneak attack on a city of a player we're not at war with. Returns true if operation started.
bool CvMilitaryAI::RequestSneakAttack(PlayerTypes eEnemy)
{
	CvMilitaryTarget target;
	CvAIOperation* pOperation = 0;
	int iOperationID;

	// Let's only allow us to be sneak attacking one opponent at a time, so abort if already have one of these operations active against any opponent
	if (m_pPlayer->haveAIOperationOfType(AI_OPERATION_NAVAL_SNEAK_ATTACK, &iOperationID))
	{
		return false;
	}
	if (m_pPlayer->haveAIOperationOfType(AI_OPERATION_SNEAK_CITY_ATTACK, &iOperationID))
	{
		return false;
	}

	target = FindBestAttackTarget(AI_OPERATION_SNEAK_CITY_ATTACK, eEnemy);
	if(target.m_pTargetCity)
	{
		if(target.m_bAttackBySea)
		{
			if(IsAttackReady(MUFORMATION_NAVAL_INVASION, AI_OPERATION_NAVAL_SNEAK_ATTACK))
			{
				pOperation = m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_SNEAK_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
				if(pOperation != NULL && !pOperation->ShouldAbort())
				{
					return true;
				}
			}
			else
			{
				m_iNumNavalAttacksRequested++;
				m_eArmyTypeBeingBuilt = (m_iNumLandAttacksRequested > m_iNumNavalAttacksRequested) ? ARMY_TYPE_LAND : ARMY_TYPE_NAVAL_INVASION;
			}
		}
		else
		{
			if(IsAttackReady((GC.getGame().getHandicapInfo().GetID() > 4 && !(GC.getMap().GetAIMapHint() & 1)) ? MUFORMATION_BIGGER_CITY_ATTACK_FORCE : MUFORMATION_BASIC_CITY_ATTACK_FORCE, AI_OPERATION_SNEAK_CITY_ATTACK))
			{
				pOperation = m_pPlayer->addAIOperation(AI_OPERATION_SNEAK_CITY_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
				if(pOperation != NULL && !pOperation->ShouldAbort())
				{
					return true;
				}
			}
			else
			{
				m_iNumLandAttacksRequested++;
				m_eArmyTypeBeingBuilt = (m_iNumLandAttacksRequested > m_iNumNavalAttacksRequested) ? ARMY_TYPE_LAND : ARMY_TYPE_NAVAL_INVASION;
			}
		}
	}
	return false;
}

/// Send an army to force concessions
bool CvMilitaryAI::RequestShowOfForce(PlayerTypes eEnemy)
{
	CvMilitaryTarget target;

	target = FindBestAttackTarget(AI_OPERATION_SNEAK_CITY_ATTACK, eEnemy);
	if(target.m_pTargetCity)
	{
		if (target.m_bAttackBySea)
		{
			CvAIOperation* pOperation = m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_SNEAK_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
			if(pOperation != NULL && !pOperation->ShouldAbort())
			{
				return true;
			}
		}
		else
		{
			CvAIOperation* pOperation = m_pPlayer->addAIOperation(AI_OPERATION_SMALL_CITY_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
			if(pOperation != NULL && !pOperation->ShouldAbort())
			{
				return true;
			}
		}
	}

	return false;
}


/// Ask to send a nuke at an enemy
bool CvMilitaryAI::RequestNukeAttack(PlayerTypes eEnemy)
{
	if(m_pPlayer->getNumNukeUnits() > 0)
	{
		CvAIOperation* pOperation = m_pPlayer->addAIOperation(AI_OPERATION_NUKE_ATTACK, eEnemy);
		if(pOperation != NULL && pOperation->GetOperationState() != AI_OPERATION_STATE_ABORTED)
		{
			return true;
		}
	}

	return false;
}


/// Send an army to force concessions
bool CvMilitaryAI::RequestPillageAttack(PlayerTypes eEnemy)
{
	int iNumRequiredSlots = 0;
	int iLandReservesUsed = 0;
	int iFilledSlots = 0;
	iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_FAST_PILLAGERS, false, &iNumRequiredSlots, &iLandReservesUsed);
	if(iFilledSlots >= iNumRequiredSlots && iLandReservesUsed <= GetLandReservesAvailable())
	{
		CvAIOperation* pOperation = m_pPlayer->addAIOperation(AI_OPERATION_PILLAGE_ENEMY, eEnemy);
		if(pOperation != NULL && !pOperation->ShouldAbort())
		{
			return true;
		}
	}

	return false;
}


/// Send an army to take a city
bool CvMilitaryAI::RequestBasicAttack(PlayerTypes eEnemy, int iNumUnitsWillingBuild)
{
	if(UsesWarArmies() && eEnemy >= 0 && eEnemy < MAX_MAJOR_CIVS && GET_TEAM(m_pPlayer->getTeam()).isAtWar(GET_PLAYER(eEnemy).getTeam()))
	{
		if(GC.getSP_ARMY_SHIPS() >= 2)
			return false;
		return RequestSpecificAttack(FindKnownNavalTarget(eEnemy, false), iNumUnitsWillingBuild);
	}
	CvMilitaryTarget target = FindBestAttackTarget(AI_OPERATION_BASIC_CITY_ATTACK, eEnemy);
	return RequestSpecificAttack(target, iNumUnitsWillingBuild);
}

/// War armies and replacements may already have used part of the reserve counted at the start of the turn
int CvMilitaryAI::LandAvailableForInvasion(PlayerTypes eEnemy) const
{
	if(UsesWarArmies() && GC.getSP_ARMY_SHIPS() < 2 && GET_PLAYER(eEnemy).isMajorCiv() &&
	        GET_TEAM(m_pPlayer->getTeam()).isAtWar(GET_PLAYER(eEnemy).getTeam()))
		return GetNumSpareForArmy();
	return GetLandReservesAvailable();
}

/// Send a navy to take a city
bool CvMilitaryAI::RequestPureNavalAttack(PlayerTypes eEnemy, int iNumUnitsWillingBuild)
{
	const bool bWar = UsesWarArmies() && eEnemy >= 0 && eEnemy < MAX_MAJOR_CIVS &&
	        GET_TEAM(m_pPlayer->getTeam()).isAtWar(GET_PLAYER(eEnemy).getTeam());
	if(bWar && GC.getSP_ARMY_SHIPS() >= 2)
		return false;
	CvAIOperation* pOperation = NULL;
	CvMilitaryTarget target;
	int iNumRequiredSlots = 0;
	int iLandReservesUsed = 0;
	int iFilledSlots = 0;

	target = bWar ? FindKnownNavalTarget(eEnemy, true) : FindBestAttackTarget(AI_OPERATION_PURE_NAVAL_CITY_ATTACK, eEnemy);
	if(target.m_pTargetCity)
	{
		iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_PURE_NAVAL_CITY_ATTACK, true, &iNumRequiredSlots, &iLandReservesUsed);
		if((iNumRequiredSlots - iFilledSlots) <= iNumUnitsWillingBuild &&
		        (!bWar || iLandReservesUsed <= GetNumSpareForArmy()))
		{
			pOperation = m_pPlayer->addAIOperation(AI_OPERATION_PURE_NAVAL_CITY_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
		}

		if(pOperation != NULL && !pOperation->ShouldAbort())
		{
			return true;
		}
	}
	return false;
}

/// Request for an attack on a city state
bool CvMilitaryAI::RequestCityStateAttack(PlayerTypes eEnemy)
{
	CvMilitaryTarget target;
	CvAIOperation* pOperation = 0;

	target = FindBestAttackTarget(AI_OPERATION_CITY_STATE_ATTACK, eEnemy);
	if(target.m_pTargetCity)
	{
		if(target.m_bAttackBySea)
		{
			if(IsAttackReady(MUFORMATION_CITY_STATE_INVASION, AI_OPERATION_CITY_STATE_NAVAL_ATTACK))
			{
				pOperation = m_pPlayer->addAIOperation(AI_OPERATION_CITY_STATE_NAVAL_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
				if(pOperation != NULL && !pOperation->ShouldAbort())
				{
					return true;
				}
			}
			else
			{
				m_iNumNavalAttacksRequested++;
				m_eArmyTypeBeingBuilt = (m_iNumLandAttacksRequested > m_iNumNavalAttacksRequested) ? ARMY_TYPE_LAND : ARMY_TYPE_NAVAL_INVASION;
			}
		}
		else
		{
			if(IsAttackReady(MUFORMATION_CITY_STATE_ATTACK_FORCE, AI_OPERATION_CITY_STATE_ATTACK))
			{
				pOperation = m_pPlayer->addAIOperation(AI_OPERATION_CITY_STATE_ATTACK, eEnemy, target.m_pTargetCity->getArea(), target.m_pTargetCity, target.m_pMusterCity);
				if(pOperation != NULL && !pOperation->ShouldAbort())
				{
					return true;
				}
			}
			else
			{
				m_iNumLandAttacksRequested++;
				m_eArmyTypeBeingBuilt = (m_iNumLandAttacksRequested > m_iNumNavalAttacksRequested) ? ARMY_TYPE_LAND : ARMY_TYPE_NAVAL_INVASION;
			}
		}

		return true;
	}
	return false;
}

bool CvMilitaryAI::RequestSpecificAttack(CvMilitaryTarget kTarget, int iNumUnitsWillingToBuild)
{
	CvAIOperation* pOperation = NULL;
	int iNumRequiredSlots = 0;
	int iLandReservesUsed = 0;
	int iFilledSlots = 0;

	if(kTarget.m_pTargetCity)
	{
		if(kTarget.m_bAttackBySea)
		{
			if(UsesWarArmies() && GET_PLAYER(kTarget.m_pTargetCity->getOwner()).isMajorCiv() &&
			        (m_kArmies.FindOfTarget(*kTarget.m_pTargetCity) != NULL ||
			         (GC.getSP_ARMY_SHIPS() >= 2 && GET_TEAM(m_pPlayer->getTeam()).isAtWar(kTarget.m_pTargetCity->getTeam()))))
				return false;
			iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_NAVAL_INVASION, true, &iNumRequiredSlots, &iLandReservesUsed);
			if((iNumRequiredSlots - iFilledSlots) <= iNumUnitsWillingToBuild && iLandReservesUsed <= LandAvailableForInvasion(kTarget.m_pTargetCity->getOwner()))
			{
				pOperation = m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_ATTACK, kTarget.m_pTargetCity->getOwner(), kTarget.m_pTargetCity->getArea(), kTarget.m_pTargetCity, kTarget.m_pMusterCity);
			}
		}
		else if(UsesWarArmies() && GET_PLAYER(kTarget.m_pTargetCity->getOwner()).isMajorCiv())
		{
			// A field army goes there instead. It starts in UpdateOperations: diplomacy may ask here in another player's turn
			return false;
		}
		else
		{
			iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer,(GC.getGame().getHandicapInfo().GetID() > 4 && !(GC.getMap().GetAIMapHint() & 1)) ? MUFORMATION_BIGGER_CITY_ATTACK_FORCE : MUFORMATION_BASIC_CITY_ATTACK_FORCE, false, &iNumRequiredSlots, &iLandReservesUsed);
			if((iNumRequiredSlots - iFilledSlots) <= iNumUnitsWillingToBuild && iLandReservesUsed <= GetLandReservesAvailable())
			{
				pOperation = m_pPlayer->addAIOperation(AI_OPERATION_BASIC_CITY_ATTACK, kTarget.m_pTargetCity->getOwner(), kTarget.m_pTargetCity->getArea(), kTarget.m_pTargetCity, kTarget.m_pMusterCity);
				if (pOperation != NULL && !pOperation->ShouldAbort() && kTarget.m_pTargetCity->isCoastal(GC.getMIN_WATER_SIZE_FOR_OCEAN()))
				{
					int iFlavorNaval = m_pPlayer->GetFlavorManager()->GetPersonalityIndividualFlavor((FlavorTypes)GC.getInfoTypeForString("FLAVOR_NAVAL"));
					int iNumSuperiority = m_pPlayer->numOperationsOfType(AI_OPERATION_NAVAL_SUPERIORITY);
					int iNumBombard = m_pPlayer->numOperationsOfType(AI_OPERATION_NAVAL_BOMBARDMENT);
					int iMaxOperations = iFlavorNaval / 2;
					if(GC.getMap().GetAIMapHint() & 1)
					{
						iMaxOperations *= 2;
					}
					if (iNumSuperiority+iNumBombard <= iMaxOperations)
						m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_SUPERIORITY, NO_PLAYER);
				}
			}
		}

		if(pOperation != NULL && !pOperation->ShouldAbort())
		{
			return true;
		}
	}
	return false;
}

/// Get a pointer to the sneak attack operation against a target
CvAIOperation* CvMilitaryAI::GetSneakAttackOperation(PlayerTypes eEnemy)
{
	int iOperationID;
	bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(AI_OPERATION_SNEAK_CITY_ATTACK, &iOperationID, eEnemy);

	if(bHasOperationUnderway)
	{
		return m_pPlayer->getAIOperation(iOperationID);
	}
	else
	{
		bool bHasOperationOfType = m_pPlayer->haveAIOperationOfType(AI_OPERATION_NAVAL_SNEAK_ATTACK, &iOperationID, eEnemy);

		if(bHasOperationOfType)
		{
			return m_pPlayer->getAIOperation(iOperationID);
		}
	}

	return NULL;
}

/// Get a pointer to the show of force operation against a target
CvAIOperation* CvMilitaryAI::GetShowOfForceOperation(PlayerTypes eEnemy)
{
	int iOperationID;
	bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(AI_OPERATION_SMALL_CITY_ATTACK, &iOperationID, eEnemy);

	if(bHasOperationUnderway)
	{
		return m_pPlayer->getAIOperation(iOperationID);
	}

	return NULL;
}

/// Get a pointer to the basic attack against a target
CvAIOperation* CvMilitaryAI::GetBasicAttackOperation(PlayerTypes eEnemy)
{
	int iOperationID;
	bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(AI_OPERATION_BASIC_CITY_ATTACK, &iOperationID, eEnemy);

	if(bHasOperationUnderway)
	{
		return m_pPlayer->getAIOperation(iOperationID);
	}
	else
	{
		bool bHasOperationOfType = m_pPlayer->haveAIOperationOfType(AI_OPERATION_NAVAL_ATTACK, &iOperationID, eEnemy);

		if(bHasOperationOfType)
		{
			return m_pPlayer->getAIOperation(iOperationID);
		}
	}

	return NULL;
}

/// Get a pointer to the basic attack against a target
CvAIOperation* CvMilitaryAI::GetCityStateAttackOperation(PlayerTypes eEnemy)
{
	int iOperationID;
	bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(AI_OPERATION_CITY_STATE_ATTACK, &iOperationID, eEnemy);

	if(bHasOperationUnderway)
	{
		return m_pPlayer->getAIOperation(iOperationID);
	}
	else
	{
		bool bHasOperationOfType = m_pPlayer->haveAIOperationOfType(AI_OPERATION_CITY_STATE_NAVAL_ATTACK, &iOperationID, eEnemy);

		if(bHasOperationOfType)
		{
			return m_pPlayer->getAIOperation(iOperationID);
		}
	}

	return NULL;
}

/// Get a pointer to the pure naval operation against a target
CvAIOperation* CvMilitaryAI::GetPureNavalAttackOperation(PlayerTypes eEnemy)
{
	int iOperationID;
	bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(AI_OPERATION_PURE_NAVAL_CITY_ATTACK, &iOperationID, eEnemy);

	if(bHasOperationUnderway)
	{
		return m_pPlayer->getAIOperation(iOperationID);
	}

	return NULL;
}

/// Whether this is a warship, and the player has or trains as many of them as it wants (ComputeRecommendedNavySize). Then no city chooses another
/// one and no money goes into it, except for operations. What pChoosing, if any, has already begun to build is still wanted.
bool CvMilitaryAI::IsSurplusWarship(UnitTypes eUnit, const CvCity* pChoosing) const
{
	const CvUnitEntry* pkUnit = GC.getUnitInfo(eUnit);
	if(!SP_SMART_WAR_AI_ON || !m_pPlayer->isMajorCiv() || m_pPlayer->isHuman() || !pkUnit || pkUnit->GetDomainType() != DOMAIN_SEA ||
		(pkUnit->GetCombat() <= 0 && pkUnit->GetRangedCombat() <= 0) || (pChoosing && pChoosing->getUnitProduction(eUnit) > 0))
		return false;
	switch(pkUnit->GetDefaultUnitAIType())
	{
	case UNITAI_ATTACK_SEA:
	case UNITAI_ASSAULT_SEA:
	case UNITAI_ESCORT_SEA:
		break;
	case UNITAI_CARRIER_SEA:
		if(MilitaryAIHelpers::IsTestStrategy_NeedAirCarriers(m_pPlayer))
			return false;
		break;
	default:
		return false;	// explorers and ships for nuclear missiles have other tasks
	}

	int iShips = 0;
	int iLoop;
	for(const CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(pUnit->getDomainType() == DOMAIN_SEA && pUnit->IsCanAttack())	// as in UpdateBaseData
			iShips++;
	}
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		if(pCity == pChoosing)
			continue;
		for(const OrderData* pOrder = pCity->headOrderQueueNode(); pOrder != NULL; pOrder = pCity->nextOrderQueueNode(pOrder))
		{
			const CvUnitEntry* pkOrder = pOrder->eOrderType == ORDER_TRAIN ? GC.getUnitInfo((UnitTypes)pOrder->iData1) : NULL;
			if(pkOrder && pkOrder->GetDomainType() == DOMAIN_SEA && (pkOrder->GetCombat() > 0 || pkOrder->GetRangedCombat() > 0))
				iShips++;
		}
	}
	return iShips >= MilitaryAIHelpers::ComputeRecommendedNavySize(m_pPlayer);
}

/// Spend money to quickly add a unit of this domain to a city. It has to be good for one of the jobs, which come in the order of preference.
/// With shares for the domain they decide between all these units
CvUnit* CvMilitaryAI::BuyEmergencyUnit(CvCity* pCity, DomainTypes eDomain, UnitAITypes eJob, UnitAITypes eSecondJob, UnitAITypes eThirdJob)
{
	const UnitAITypes aeJobs[] = {eJob, eSecondJob, eThirdJob};
	CvUnitProductionAI* pUnitAI = pCity->GetCityStrategyAI()->GetUnitProductionAI();
	if(CvUnitShares::IsUsed(*m_pPlayer, eDomain))
		return BuyEmergencyUnit(pUnitAI->RecommendPurchase(eDomain, aeJobs, 3, false /*bForOperation*/), pCity);

	for(int i = 0; i < 3; i++)
	{
		const UnitTypes eUnit = pUnitAI->RecommendUnit(aeJobs[i]);
		CvUnit* pUnit = eUnit == NO_UNIT || IsSurplusWarship(eUnit, NULL) ? NULL : BuyEmergencyUnit(eUnit, pCity);
		if(pUnit)
			return pUnit;
	}
	return NULL;
}

/// Spend money on the last unit of an operation. It has to be good for the job, and the shares decide between such units
CvUnit* CvMilitaryAI::BuyUnitForOperation(UnitAITypes eJob, CvCity* pCity)
{
	CvUnitProductionAI* pUnitAI = pCity->GetCityStrategyAI()->GetUnitProductionAI();
	UnitTypes eUnit = pUnitAI->RecommendUnit(eJob);
	const CvUnitEntry* pkUnit = eUnit == NO_UNIT ? NULL : GC.getUnitInfo(eUnit);
	if(pkUnit && CvUnitShares::IsUsed(*m_pPlayer, (DomainTypes)pkUnit->GetDomainType()))
		eUnit = pUnitAI->RecommendPurchase((DomainTypes)pkUnit->GetDomainType(), &eJob, 1, true /*bForOperation*/);
	return BuyEmergencyUnit(eUnit, pCity);
}

/// Spend money to quickly add this unit to a city
CvUnit* CvMilitaryAI::BuyEmergencyUnit(UnitTypes eType, CvCity* pCity)
{
	const bool bSmartWar = SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv() && !m_pPlayer->isHuman();
	bool bIsVenice = m_pPlayer->GetPlayerTraits()->IsNoAnnexing();

	// No units in puppet cities except for Venice!
	if(pCity->IsPuppet() && !bIsVenice)
	{
		return NULL;
	}

	if(eType != NO_UNIT)
	{
		// Can we buy the primary unit type at the start city?
		if(pCity->IsCanPurchase(/*bTestPurchaseCost*/ true, /*bTestTrainable*/ true, eType, NO_BUILDING, NO_PROJECT, YIELD_GOLD))
		{
			int iGoldCost = pCity->GetPurchaseCost(eType);
			int iPriority = GC.getAI_GOLD_PRIORITY_UNIT();
			if(m_pPlayer->GetEconomicAI()->CanWithdrawMoneyForPurchase(PURCHASE_TYPE_UNIT, iGoldCost, iPriority))
			{
				if(pCity->getOwner() == m_pPlayer->GetID())		// Player must own the city or this will create a unit for another player
				{
					// This is an EXTRA build for the operation beyond any that are already assigned to this city, so pass in the right flag to CreateUnit()
					int iResult = pCity->CreateUnit(eType, true, false, NO_UNITAI, false /*bUseToSatisfyOperation*/);

					CvAssertMsg(iResult != FFreeList::INVALID_INDEX, "Unable to create unit");

					if (iResult != FFreeList::INVALID_INDEX)
					{
						CvUnit* pUnit = m_pPlayer->getUnit(iResult);
						if(!pUnit)
							return NULL;
						if(bSmartWar)
						{
							if(pUnit->isDelayedDeath() || pUnit->IsDead())
								return NULL;
							// Direct military purchases do not fire CityTrained.
							RecordSPRecruit(*pUnit, true);
						}
						m_pPlayer->GetTreasury()->LogExpenditure((CvString)pUnit->getUnitInfo().GetText(), iGoldCost, 7);
						m_pPlayer->GetTreasury()->ChangeGold(-iGoldCost);

#if defined(MOD_BUGFIX_MOVE_AFTER_PURCHASE)
						if (!pUnit->getUnitInfo().CanMoveAfterPurchase())
						{
#endif
							pUnit->setMoves(0);
#if defined(MOD_BUGFIX_MOVE_AFTER_PURCHASE)
						}
#endif

						CvString szMsg;
						szMsg.Format("Emergency Unit Purchased: %s, ", pUnit->getUnitInfo().GetDescription());
						szMsg += pCity->getName();
						m_pPlayer->GetTacticalAI()->LogTacticalMessage(szMsg);

						return pUnit;
					}
					else
					{
						return NULL;
					}
				}
			}
		}

		// Try again with Faith
		if(pCity->IsCanPurchase(/*bTestPurchaseCost*/ true, /*bTestTrainable*/ true, eType, NO_BUILDING, NO_PROJECT, YIELD_FAITH))
		{
			int iFaithCost = pCity->GetFaithPurchaseCost(eType, false /*bIncludeBeliefDiscounts*/);

			if(pCity->getOwner() == m_pPlayer->GetID())		// Player must own the city or this will create a unit for another player
			{
				// Legacy emergency purchases spend faith before creation.
				if(!bSmartWar)
					m_pPlayer->ChangeFaith(-iFaithCost);

				int iResult = pCity->CreateUnit(eType, false, true, NO_UNITAI, false /*bUseToSatisfyOperation*/);
				CvAssertMsg(bSmartWar || iResult != FFreeList::INVALID_INDEX, "Unable to create unit");
				CvUnit* pUnit = iResult != FFreeList::INVALID_INDEX ? m_pPlayer->getUnit(iResult) : NULL;
				if(!pUnit)
					return NULL;
				if(bSmartWar)
				{
					if(pUnit->isDelayedDeath() || pUnit->IsDead())
						return NULL;
					m_pPlayer->ChangeFaith(-iFaithCost);
					RecordSPRecruit(*pUnit, true);
				}
#if defined(MOD_BUGFIX_MOVE_AFTER_PURCHASE)
				if (!pUnit->getUnitInfo().CanMoveAfterPurchase())
				{
#endif
					pUnit->setMoves(0);
#if defined(MOD_BUGFIX_MOVE_AFTER_PURCHASE)
				}
#endif

				CvString szMsg;
				szMsg.Format("Emergency Faith Unit Purchase: %s, ", pUnit->getUnitInfo().GetDescription());
				szMsg += pCity->getName();
				m_pPlayer->GetTacticalAI()->LogTacticalMessage(szMsg);

				return pUnit;
			}
		}
	}
	return NULL;
}

/// Spend money to quickly add a defensive building to a city
bool CvMilitaryAI::BuyEmergencyBuilding(CvCity* pCity)
{
	// Loop through adding the available buildings
	for(int iBldgLoop = 0; iBldgLoop < GC.GetGameBuildings()->GetNumBuildings(); iBldgLoop++)
	{
		const BuildingTypes eBldg = static_cast<BuildingTypes>(iBldgLoop);
		CvBuildingEntry* pkBuildingInfo = GC.GetGameBuildings()->GetEntry(eBldg);
		if(pkBuildingInfo)
		{
			// Make sure this building can be built now
			if(pCity->canConstruct(eBldg) && pkBuildingInfo->GetDefenseModifier() > 0)
			{
				if(pCity->IsCanPurchase(/*bTestPurchaseCost*/ true, /*bTestTrainable*/ true, NO_UNIT, eBldg, NO_PROJECT, YIELD_GOLD))
				{
					int iGoldCost = pCity->GetPurchaseCost(eBldg);
					int iPriority = GC.getAI_GOLD_PRIORITY_DEFENSIVE_BUILDING();
					if(m_pPlayer->GetEconomicAI()->CanWithdrawMoneyForPurchase(PURCHASE_TYPE_BUILDING, iGoldCost, iPriority))
					{
						m_pPlayer->GetTreasury()->LogExpenditure((CvString)pkBuildingInfo->GetText(), iGoldCost, 8);
						m_pPlayer->GetTreasury()->ChangeGold(-iGoldCost);
						int iResult = pCity->CreateBuilding(eBldg);

						DEBUG_VARIABLE(iResult);
						CvAssertMsg(iResult != FFreeList::INVALID_INDEX, "Unable to create building");

						CvString szMsg;
						szMsg.Format("Emergency Building Purchased: %s, ", pkBuildingInfo->GetDescription());
						szMsg += pCity->getName();
						m_pPlayer->GetTacticalAI()->LogTacticalMessage(szMsg);
					}
				}
			}
		}
	}
	return false;
}

// FINDING BEST CITIES TO TARGET

/// Best target by land OR sea
CvMilitaryTarget CvMilitaryAI::FindBestAttackTarget(AIOperationTypes eAIOperationType, PlayerTypes eEnemy, int* piWinningScore)
{
	int iFriendlyLoop;
	int iEnemyLoop;
	int iUnitLoop;
	CvCity* pFriendlyCity;
	CvCity* pEnemyCity;
	CvUnit* pLoopUnit;
	static CvWeightedVector<CvMilitaryTarget, SAFE_ESTIMATE_NUM_CITIES* 10, true> weightedTargetList;
	CvMilitaryTarget chosenTarget;
	CvPlayer &kEnemy = GET_PLAYER(eEnemy);

	// Barbarians: only cities that we know and could take now, as far as we can see, with the troops that we can spare
	const bool bBarbarians = eEnemy == BARBARIAN_PLAYER;
	bool bCanShipTroops = false;
	if(bBarbarians && GC.getBARBARIAN_SIEGE_BY_SEA() > 0)
	{
		int iRequired = 0;
		bCanShipTroops = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_NAVAL_INVASION, true, &iRequired) >= iRequired;
	}

	// Estimate the relative strength of units near our cities and near their cities (can't use TacticalAnalysisMap because we may not be at war - and that it isn't current if we are calling this from the DiploAI)
	for (pFriendlyCity = m_pPlayer->firstCity(&iFriendlyLoop); pFriendlyCity != NULL; pFriendlyCity = m_pPlayer->nextCity(&iFriendlyLoop))
	{
		if(bBarbarians)
		{
			// The troops that could meet here, if there is anything to go for
			pFriendlyCity->iScratch = 0;
			for(pEnemyCity = kEnemy.firstCity(&iEnemyLoop); pEnemyCity != NULL; pEnemyCity = kEnemy.nextCity(&iEnemyLoop))
			{
				if(pEnemyCity->isRevealed(m_pPlayer->getTeam(), false) && plotDistance(pFriendlyCity->getX(), pFriendlyCity->getY(), pEnemyCity->getX(), pEnemyCity->getY()) <= GC.getBARBARIAN_SIEGE_RANGE())
				{
					int iPower = 0;
					GetBarbarianSiegeFormation(pFriendlyCity->plot(), &iPower);
					pFriendlyCity->iScratch = iPower;
					break;
				}
			}
			continue;
		}
		CvPlot* pPlot = pFriendlyCity->plot();
		int iX = pPlot->getX();
		int iY = pPlot->getY();
		bool bGeneralInTheVicinity = false;
		int iPower = 0;
		for (pLoopUnit = m_pPlayer->firstUnit(&iUnitLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iUnitLoop))
		{
			if (pLoopUnit->IsCombatUnit())
			{
				int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), iX, iY);
				if (iDistance <= 5)
				{
					iPower += pLoopUnit->GetPower();
				}
			}
			if (!bGeneralInTheVicinity && pLoopUnit->IsGreatGeneral())
			{
				int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), iX, iY);
				if (iDistance <= 5)
				{
					bGeneralInTheVicinity = true;
				}
			}
		}
		if (bGeneralInTheVicinity)
		{
			iPower *= 11;
			iPower /= 10;
		}
		pFriendlyCity->iScratch = iPower;
	}
	for(pEnemyCity = kEnemy.firstCity(&iEnemyLoop); pEnemyCity != NULL; pEnemyCity = kEnemy.nextCity(&iEnemyLoop))
	{
		CvPlot* pPlot = pEnemyCity->plot();
		if(bBarbarians)
		{
			// -1 = no target. The tile may be known from the time before the city, so ask the city itself
			pEnemyCity->iScratch = pEnemyCity->isRevealed(m_pPlayer->getTeam(), false) ? GetBarbarianDefense(*pEnemyCity) : -1;
		}
		else if(pPlot->isRevealed(m_pPlayer->getTeam()))
		{
			int iX = pPlot->getX();
			int iY = pPlot->getY();
			bool bGeneralInTheVicinity = false;
			int iPower = 0;
			for (pLoopUnit = kEnemy.firstUnit(&iUnitLoop); pLoopUnit != NULL; pLoopUnit = kEnemy.nextUnit(&iUnitLoop))
			{
				if (pLoopUnit->IsCombatUnit())
				{
					int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), iX, iY);
					if (iDistance <= 5)
					{
						iPower += pLoopUnit->GetPower();
					}
				}
				if (!bGeneralInTheVicinity && pLoopUnit->IsGreatGeneral())
				{
					int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), iX, iY);
					if (iDistance <= 5)
					{
						bGeneralInTheVicinity = true;
					}
				}
			}
			if (bGeneralInTheVicinity)
			{
				iPower *= 11;
				iPower /= 10;
			}
			pEnemyCity->iScratch = iPower;
		}
	}

	// Keep available reserves out of new expeditionary armies on a
	// depleted front. Retaking visible home cities and local defence
	// remain possible; do not disband existing armies in contact.
	const bool regroup = (eAIOperationType == AI_OPERATION_BASIC_CITY_ATTACK ||
		eAIOperationType == AI_OPERATION_PURE_NAVAL_CITY_ATTACK) && ShouldSPRegroup(eEnemy);

	// Build a list of all the possible start city/target city pairs
	static CvWeightedVector<CvMilitaryTarget, SAFE_ESTIMATE_NUM_CITIES* 10, true> prelimWeightedTargetList;
	prelimWeightedTargetList.clear();
	for(pFriendlyCity = m_pPlayer->firstCity(&iFriendlyLoop); pFriendlyCity != NULL; pFriendlyCity = m_pPlayer->nextCity(&iFriendlyLoop))
	{
		for(pEnemyCity = GET_PLAYER(eEnemy).firstCity(&iEnemyLoop); pEnemyCity != NULL; pEnemyCity = GET_PLAYER(eEnemy).nextCity(&iEnemyLoop))
		{
			// Too strong, for now
			if(bBarbarians && (pEnemyCity->iScratch < 0 || pFriendlyCity->iScratch <= 0 || (__int64)pFriendlyCity->iScratch * 100 < (__int64)pEnemyCity->iScratch * GC.getBARBARIAN_SIEGE_STRENGTH_PERCENT()))
			{
				continue;
			}
			if(bBarbarians && (plotDistance(pFriendlyCity->getX(), pFriendlyCity->getY(), pEnemyCity->getX(), pEnemyCity->getY()) > GC.getBARBARIAN_SIEGE_RANGE()))
			{
				continue;
			}
			if(pEnemyCity->plot()->isRevealed(m_pPlayer->getTeam()))
			{
				// The old naval choices run after the land army starts. IsCityAlreadyTargeted sees operations only
				if(!bBarbarians && kEnemy.isMajorCiv() && UsesWarArmies() &&
				        m_kArmies.FindOfTarget(*pEnemyCity) != NULL)
					continue;
				if(regroup && (!pEnemyCity->plot()->isVisible(m_pPlayer->getTeam(), false) ||
					pEnemyCity->getOriginalOwner() != m_pPlayer->GetID()))
					continue;
				CvMilitaryTarget target;
				int iWeight;
				target.m_pMusterCity = pFriendlyCity;
				target.m_pTargetCity = pEnemyCity;
				target.iMusterNearbyUnitPower = pFriendlyCity->iScratch;
				target.iTargetNearbyUnitPower = pEnemyCity->iScratch;

				if (eAIOperationType == AI_OPERATION_PURE_NAVAL_CITY_ATTACK)
				{
					target.m_bAttackBySea = true;
					if (target.m_pMusterCity->isCoastal() && target.m_pTargetCity->isCoastal())
					{
						target.m_iPathLength = plotDistance(target.m_pMusterCity->getX(), target.m_pMusterCity->getY(), target.m_pTargetCity->getX(), target.m_pTargetCity->getY());
					}
				}

				else
				{
					ShouldAttackBySea(eEnemy, target);

					// By sea is also what is shorter that way. If they only go over land, there has to be a way, and it may be a long one
					if (bBarbarians && target.m_bAttackBySea && GC.getBARBARIAN_SIEGE_BY_SEA() <= 0)
					{
						target.m_bAttackBySea = false;
						target.m_iPathLength = GC.getStepFinder().GetStepDistanceBetweenPoints(m_pPlayer->GetID(), eEnemy, pFriendlyCity->plot(), pEnemyCity->plot());
						if (target.m_iPathLength <= 0)
						{
							continue;
						}
					}

					if (!pFriendlyCity->isCoastal() && target.m_bAttackBySea)
					{
						continue;
					}
					// Leave a failed land hunt out of the shortlist. A naval operation can still go there.
					if(bBarbarians && !target.m_bAttackBySea && eAIOperationType == AI_OPERATION_BASIC_CITY_ATTACK &&
					        UsesWarArmies() && GC.getSP_ARMY_KING_HUNTS() > 0 && m_kArmies.IsRestingTarget(*pEnemyCity))
					{
						continue;
					}
					if (bBarbarians && !target.m_bAttackBySea && !CanReachBarbarianCity(pFriendlyCity->plot(), pEnemyCity->plot()))
					{
						continue;
					}
					if (bBarbarians && target.m_bAttackBySea)
					{
						if (!bCanShipTroops || !FindBarbarianSiegeForce(MUFORMATION_NAVAL_INVASION, pFriendlyCity->plot(), target.iMusterNearbyUnitPower) ||
						        (__int64)target.iMusterNearbyUnitPower * 100 < (__int64)target.iTargetNearbyUnitPower * GC.getBARBARIAN_SIEGE_STRENGTH_PERCENT())
						{
							continue;
						}
					}
				}

				if(target.m_iPathLength > 0)
				{
					iWeight = (10000 - target.m_iPathLength);   // Start by using the path length as the weight, shorter paths have higher weight
					prelimWeightedTargetList.push_back(target, iWeight);
				}
			}
		}
	}

	// Let's score the 25 shortest paths ... anything more than that means there are too many interior cities from one (or both) sides being considered
	prelimWeightedTargetList.SortItems();
	weightedTargetList.clear();
	int iTargetsConsidered = 0;
	for (int iI = 0; iI < prelimWeightedTargetList.size() && iTargetsConsidered < 25; iI++)
	{
		CvMilitaryTarget target = prelimWeightedTargetList.GetElement(iI);
		int iWeight;

		// If a sea target, we haven't checked the path yet.  Do that now
		if (target.m_bAttackBySea)
		{
			if (!target.m_pMusterCity->isCoastal())
			{
				continue;
			}
			if (!target.m_pTargetCity->isCoastal())
			{
				continue;
			}
			CvPlot *pSeaPlotNearMuster = GetCoastalPlotAdjacentToTarget(target.m_pMusterCity->plot(), NULL);
			CvPlot *pSeaPlotNearTarget = GetCoastalPlotAdjacentToTarget(target.m_pTargetCity->plot(), NULL);
			if(!GC.getStepFinder().DoesPathExist(m_pPlayer->GetID(), eEnemy, pSeaPlotNearMuster, pSeaPlotNearTarget))
			{
				continue;
			}
		}

		iWeight = ScoreTarget(target, eAIOperationType);
		weightedTargetList.push_back(target, iWeight);
		iTargetsConsidered++;
	}

	// Didn't find anything, abort
	if(weightedTargetList.size() == 0)
	{
		chosenTarget.m_pTargetCity = NULL;   // Call off the attack
		if (piWinningScore)
		{
			*piWinningScore = -1;
		}
		return chosenTarget;
	}

	weightedTargetList.SortItems();
	LogAttackTargets(eAIOperationType, eEnemy, weightedTargetList);

	if(weightedTargetList.GetTotalWeight() > 0)
	{
		RandomNumberDelegate fcn;
		fcn = MakeDelegate(&GC.getGame(), &CvGame::getJonRandNum);
		int iNumChoices = max (1, (weightedTargetList.size() * 25 / 100));
		chosenTarget = weightedTargetList.ChooseFromTopChoices(iNumChoices, &fcn, "Choosing attack target from top 25%% of choices");
		// if we need the winning score
		if (piWinningScore)
		{
			*piWinningScore = ScoreTarget(chosenTarget, eAIOperationType);
		}
		LogChosenTarget(eAIOperationType, eEnemy, chosenTarget);
	}
	else
	{
		chosenTarget.m_pTargetCity = NULL;   // Call off the attack
		if (piWinningScore)
		{
			*piWinningScore = -1;
		}
	}

	return chosenTarget;
}

/// Is it better to attack this target by sea?
void CvMilitaryAI::ShouldAttackBySea(PlayerTypes eEnemy, CvMilitaryTarget& target)
{
	CvAStarNode* pPathfinderNode;
	int iPathLength = 0;
	int iPlotDistance = plotDistance(target.m_pMusterCity->getX(), target.m_pMusterCity->getY(), target.m_pTargetCity->getX(), target.m_pTargetCity->getY());

	// Can embark
	if(GET_TEAM(m_pPlayer->getTeam()).canEmbark())
	{
		// On different landmasses?
		if(target.m_pMusterCity->getArea() != target.m_pTargetCity->getArea())
		{
			target.m_bAttackBySea = true;
			target.m_iPathLength = iPlotDistance;
			return;
		}

		// No step path between muster point and target?
		if(!GC.getStepFinder().DoesPathExist(m_pPlayer->GetID(), eEnemy, target.m_pMusterCity->plot(), target.m_pTargetCity->plot()))
		{
			target.m_bAttackBySea = true;
			target.m_iPathLength = iPlotDistance;
			return;
		}

		// Land path is over twice as long as direct path
		pPathfinderNode = GC.getStepFinder().GetLastNode();
		if(pPathfinderNode != NULL)
		{
			iPathLength = pPathfinderNode->m_iData1;
			if(iPathLength > (2 * iPlotDistance))
			{
				target.m_bAttackBySea = true;
				target.m_iPathLength = iPlotDistance;
				return;
			}
		}
	}

	// Can't embark yet
	else
	{
		if(!GC.getStepFinder().DoesPathExist(m_pPlayer->GetID(), eEnemy, target.m_pMusterCity->plot(), target.m_pTargetCity->plot()))
		{
			target.m_iPathLength = -1;  // Call off attack, no path
			return;
		}

		else
		{
			pPathfinderNode = GC.getStepFinder().GetLastNode();
			if(pPathfinderNode != NULL)
			{
				iPathLength = pPathfinderNode->m_iData1;
			}
		}
	}

	target.m_bAttackBySea = false;
	target.m_iPathLength = iPathLength;
}

/// Come up with a target priority looking at distance, strength, approaches (high score = more desirable target)
int CvMilitaryAI::ScoreTarget(CvMilitaryTarget& target, AIOperationTypes eAIOperationType)
{
	unsigned long long uliRtnValue = 1;  // Start with a high base number since divide into it later

	// Take into account distance to target (and use higher multipliers for land paths)
	if(!target.m_bAttackBySea)
	{
		if(target.m_iPathLength < 10)
		{
			uliRtnValue *= 16;
		}
		else if(target.m_iPathLength < 15)
		{
			uliRtnValue *= 8;
		}
		else if(target.m_iPathLength < 20)
		{
			uliRtnValue *= 4;
		}
		else
		{
			uliRtnValue *= 2;
		}

		// TODO - WH - relocation - should also check for an AllowsAirliftTo improvement in the vacinity
		// Double if we can assemble troops in muster city with airlifts
		if (target.m_pMusterCity->CanAirlift())
		{
			uliRtnValue *= 2;
		}
	}
	else
	{
		if(target.m_iPathLength < 12)
		{
			uliRtnValue *= 5;
		}
		else if(target.m_iPathLength < 20)
		{
			uliRtnValue *= 3;
		}
		else if(target.m_iPathLength < 30)
		{
			uliRtnValue *= 2;
		}

		// If coming over sea, inland cities are trickier
		if(!target.m_pTargetCity->plot()->isCoastalLand())
		{
			uliRtnValue /= 2;
		}
	}

	// Is this a sneak attack?  If so distance is REALLY important (want to target spaces on edge of empire)
	// So let's cube what we have so far
	if (eAIOperationType == AI_OPERATION_SNEAK_CITY_ATTACK || eAIOperationType == AI_OPERATION_NAVAL_SNEAK_ATTACK)
	{
		uliRtnValue = uliRtnValue * uliRtnValue * uliRtnValue;
	}

	CityAttackApproaches eApproaches;
	int iApproachMultiplier = 0;
	eApproaches = EvaluateMilitaryApproaches(target.m_pTargetCity, true /* Assume units coming by sea can disembark */, target.m_bAttackBySea);
	switch(eApproaches)
	{
	case ATTACK_APPROACH_UNRESTRICTED:
		iApproachMultiplier = 10;
		break;

	case ATTACK_APPROACH_OPEN:
		iApproachMultiplier = 8;
		break;

	case ATTACK_APPROACH_NEUTRAL:
		iApproachMultiplier = 4;
		break;

	case ATTACK_APPROACH_LIMITED:
		iApproachMultiplier = 2;
		break;

	case ATTACK_APPROACH_RESTRICTED:
		iApproachMultiplier = 1;
		break;

	case ATTACK_APPROACH_NONE:
		iApproachMultiplier = 0;
		break;
	}

	uliRtnValue *= iApproachMultiplier;

	// should probably give a bonus if these cities are adjacent

	// Don't want to start at a city that isn't connected to our capital
	if (!target.m_pMusterCity->IsRouteToCapitalConnected() && !target.m_pMusterCity->isCapital())
	{
		uliRtnValue /= 4;
	}

	// this won't work if we are "just checking" as the zone are only built for actual war war opponents
	// TODO come up with a better way to do this that is always correct

	int iFriendlyStrength = target.iMusterNearbyUnitPower;
	int iEnemyStrength = target.iTargetNearbyUnitPower + (target.m_pTargetCity->getStrengthValue() / 50);
	iFriendlyStrength = max(1, iFriendlyStrength);
	iEnemyStrength = max(1, iEnemyStrength);
	int iRatio = 1;
	iRatio = (iFriendlyStrength * 100) / iEnemyStrength;
	iRatio = min(1000, iRatio);
	if (target.m_pTargetCity->isBarbarian())
	{
		// An army that is twice as strong as it has to be will do. After that it matters what the city is worth
		iRatio = min(iRatio, 2 * GC.getBARBARIAN_SIEGE_STRENGTH_PERCENT());
	}
	uliRtnValue *= iRatio;

	if (target.m_pTargetCity->IsOriginalCapital())
	{
		// Clamped: these are signed defines multiplied into an unsigned value, so a negative
		// setting would otherwise wrap into a near-maximum score for every original capital
		uliRtnValue *= (unsigned long long)max(0, GC.getAI_MILITARY_CAPTURING_ORIGINAL_CAPITAL());
		uliRtnValue /= 100;
	}

	if (target.m_pTargetCity->getOriginalOwner() == m_pPlayer->GetID())
	{
		uliRtnValue *= (unsigned long long)max(0, GC.getAI_MILITARY_RECAPTURING_OWN_CITY());
		uliRtnValue /= 100;
	}
	
	// Don't want it to already be targeted by an operation that's not well on its way
	if(m_pPlayer->IsCityAlreadyTargeted(target.m_pTargetCity, NO_DOMAIN, 50))
	{
		uliRtnValue /= 10;
	}

	if (target.m_pTargetCity->isBarbarian())
	{
		// Its size is all that we can see of what it is worth
		uliRtnValue *= 1 + (target.m_pTargetCity->getPopulation() / 3);
		uliRtnValue = uliRtnValue * GetBarbarianCityValue(*target.m_pTargetCity) / 10000;
		return (int)min((unsigned long long)10000000, uliRtnValue);
	}

	uliRtnValue /= 1000;

	// Economic value of target
	// Signed: a negative yield term must not wrap into a huge unsigned value below
	int iEconomicValue = 1 + (target.m_pTargetCity->getPopulation() / 3);
	// TODO: unhardcode this
	// filter out all but the most productive
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_FOOD, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_PRODUCTION, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_SCIENCE, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_GOLD, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_CULTURE, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_FAITH, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_TOURISM, false) / 10;
	iEconomicValue += target.m_pTargetCity->getYieldRateTimes100(YIELD_GOLDEN_AGE_POINTS, false) / 10;
	iEconomicValue = max(1, iEconomicValue);
	uliRtnValue *= (unsigned long long)iEconomicValue;

	uliRtnValue /= 10;

	// At war, screen out expensive, poorly supported operations in favour
	// of worthwhile objectives. Do not read new information through fog.
	CvCity* objective = target.m_pTargetCity;
	const PlayerTypes enemy = objective->getOwner();
	if(SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv() && !m_pPlayer->isHuman() &&
		enemy >= 0 && enemy < MAX_MAJOR_CIVS && GET_TEAM(m_pPlayer->getTeam()).isAtWar(objective->getTeam()) &&
		objective->plot()->isVisible(m_pPlayer->getTeam(), false))
	{
		const int value = SPWarObjective::Value(objective->getPopulation(), objective->isCapital() || objective->IsOriginalCapital(),
			objective->getOriginalOwner() == m_pPlayer->GetID(), objective->getNumWorldWonders() > 0);
		const CvDiplomacyAI& diplo = *m_pPlayer->GetDiplomacyAI();
		const WarStateTypes state = diplo.GetWarState(enemy);
		const int campaign = SPWarObjective::CampaignPercent(value, target.m_iPathLength, iRatio,
			diplo.GetWarDamageLevel(enemy) >= WAR_DAMAGE_LEVEL_MAJOR, state == WAR_STATE_DEFENSIVE || state == WAR_STATE_NEARLY_DEFEATED);
		const int sustain = SPWarLosses::CampaignPercent(GetSPWarPressure(enemy), value, target.m_iPathLength,
			objective->getOriginalOwner() == m_pPlayer->GetID(), objective->isCapital() || objective->IsOriginalCapital());
		const bool priority = objective->getOriginalOwner() == m_pPlayer->GetID() ||
			objective->isCapital() || objective->IsOriginalCapital();
		const int retention = m_spCampaign.CampaignPercent(objective->plot()->GetPlotIndex(),
			GC.getGame().getElapsedGameTurns(), priority);
		const int stretch = GetSPFrontStretch(objective->plot());
		const int budget = GetSPBudgetPressure(enemy);
		// Restore the budget discount only for a reachable, damaged city
		// with local parity. Keep distance, reversal and occupation checks.
		const bool focus = IsSPResuming(enemy) && iRatio >= 100 && stretch <= 1 &&
			target.m_iPathLength <= 8 && objective->getDamage() * 3 >= objective->GetMaxHitPoints() &&
			GetSPReversals(objective->plot()->GetPlotIndex()) == 0;
		const int funding = SPCampaignProgress::CommitPercent(stretch, focus ? 0 : budget, priority);
		const int weight = campaign * sustain * retention * funding / 1000000;
		// Scale without overflowing even at the top of the unsigned range.
		uliRtnValue = uliRtnValue / 100 * weight + (uliRtnValue % 100) * weight / 100;
	}

	// 64 bits up to here: the product passed 32 bits for large late-game cities, and masking the
	// wrapped value produced an arbitrary (sometimes very small) score for the fattest target.
	return (int)min((unsigned long long)10000000, uliRtnValue);
}

/// How open an approach do we have to this city if we want to attack it?
CityAttackApproaches CvMilitaryAI::EvaluateMilitaryApproaches(CvCity* pCity, bool bAttackByLand, bool bAttackBySea)
{
	CvPlot* pLoopPlot;
	CityAttackApproaches eRtnValue = ATTACK_APPROACH_UNRESTRICTED;
	int iNumBlocked = 0;

	// Look at each of the six plots around the city
	for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
	{
		pLoopPlot = plotDirection(pCity->getX(), pCity->getY(), ((DirectionTypes)iI));

		// Blocked if edge of map
		if(pLoopPlot == NULL)
		{
			iNumBlocked++;
		}
		else
		{
			// For now, assume no one coming in over a lake
			if(pLoopPlot->isLake())
			{
				iNumBlocked++;
			}
			// Coast but attack is not by sea?
			else if(pLoopPlot->isWater() && !bAttackBySea)
			{
				iNumBlocked++;
			}
			// Land
			else if(!pLoopPlot->isWater())
			{
				if(!bAttackByLand)
				{
					iNumBlocked++;
				}
				else
				{
					if(pLoopPlot->isImpassable() || pLoopPlot->isMountain())
					{
						iNumBlocked++;
					}
				}
			}
		}
	}

	switch(iNumBlocked)
	{
	case 0:
		eRtnValue = ATTACK_APPROACH_UNRESTRICTED;
		break;
	case 1:
	case 2:
		eRtnValue = ATTACK_APPROACH_OPEN;
		break;
	case 3:
		eRtnValue = ATTACK_APPROACH_NEUTRAL;
		break;
	case 4:
		eRtnValue = ATTACK_APPROACH_LIMITED;
		break;
	case 5:
		eRtnValue = ATTACK_APPROACH_RESTRICTED;
		break;
	case 6:
		eRtnValue = ATTACK_APPROACH_NONE;
		break;
	}

	return eRtnValue;
}

/// Find the port operation operations against this enemy should leave from
CvCity* CvMilitaryAI::GetNearestCoastalCity(PlayerTypes eEnemy) const
{
	CvCity* pBestCoastalCity = NULL;
	CvCity* pLoopCity, *pEnemyCity;
	int iLoop, iEnemyLoop;
	int iBestDistance = MAX_INT;

	for(pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
	{
		if(pLoopCity->isCoastal())
		{
			for(pEnemyCity = GET_PLAYER(eEnemy).firstCity(&iEnemyLoop); pEnemyCity != NULL; pEnemyCity = GET_PLAYER(eEnemy).nextCity(&iEnemyLoop))
			{
				// Check all revealed enemy cities
				if(pEnemyCity->isCoastal() && pEnemyCity->plot()->isRevealed(m_pPlayer->getTeam()))
				{
					// On same body of water?
					if(OnSameBodyOfWater(pLoopCity, pEnemyCity))
					{
						int iDistance = plotDistance(pLoopCity->getX(), pLoopCity->getY(), pEnemyCity->getX(), pEnemyCity->getY());
						if(iDistance < iBestDistance)
						{
							iBestDistance = iDistance;
							pBestCoastalCity = pLoopCity;
						}
					}
				}
			}
		}
	}

	return pBestCoastalCity;
}

CvPlot* CvMilitaryAI::GetCoastalPlotAdjacentToTarget(CvPlot *pTarget, CvArmyAI *pArmy) const
{
	CvPlot *pCoastalPlot = NULL;
	UnitHandle pInitialUnit;
	int iBestDistance = MAX_INT;
	int iUnitID = -1;
	if (pArmy)
	{
		iUnitID = pArmy->GetFirstUnitID();
		pInitialUnit = m_pPlayer->getUnit(iUnitID);
	}

	// Find a coastal water tile adjacent to enemy city
	for(int iDirectionLoop = 0; iDirectionLoop < NUM_DIRECTION_TYPES; ++iDirectionLoop)
	{
		CvPlot* pAdjacentPlot = plotDirection(pTarget->getX(), pTarget->getY(), ((DirectionTypes)iDirectionLoop));
		if(pAdjacentPlot != NULL && pAdjacentPlot->isWater() && pAdjacentPlot->isShallowWater())
		{
			// Check for path if we have a unit, otherwise don't worry about it
			if(pInitialUnit)
			{
				if (TurnsToReachTarget(pInitialUnit, pAdjacentPlot, false /*bReusePaths*/, true /*bIgnoreUnits*/, true /*bIgnoreStacking*/) < MAX_INT)
				{
					int iDistance = plotDistance(pInitialUnit->getX(), pInitialUnit->getY(), pTarget->getX(), pTarget->getY());
					if (iDistance < iBestDistance)
					{
						iBestDistance = iDistance;
						pCoastalPlot = pAdjacentPlot;
					}
				}
			}
			else
			{
				return pAdjacentPlot;
			}
		}
	}

	return pCoastalPlot;
}

// PROVIDE MILITARY DATA TO OTHER SUBSYSTEMS

/// See if the threats we are facing have changed
ThreatTypes CvMilitaryAI::GetHighestThreat()
{
	ThreatTypes eHighestThreat = THREAT_NONE;
	ThreatTypes eMilitaryThreatType;

	PlayerTypes eLoopPlayer;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		eLoopPlayer = (PlayerTypes) iPlayerLoop;

		// Is this a player we have relations with?
		if(eLoopPlayer != m_pPlayer->GetID() && m_pDiplomacyAI->IsPlayerValid(eLoopPlayer))
		{
			eMilitaryThreatType = m_pDiplomacyAI->GetMilitaryThreat(eLoopPlayer);
			if((int)eMilitaryThreatType > (int)eHighestThreat)
			{
				eHighestThreat = eMilitaryThreatType;
			}
		}
	}
	return eHighestThreat;
}

/// How threatening are the barbarians?
int CvMilitaryAI::GetBarbarianThreatTotal()
{
	int iRtnValue = 0;

	ScanForBarbarians();

	// Major threat for each camp seen
	iRtnValue += GC.getAI_MILITARY_THREAT_WEIGHT_MAJOR() * m_iBarbarianCampCount;

	// One minor threat for every X barbarians
	iRtnValue += m_iVisibleBarbarianCount / GC.getAI_MILITARY_BARBARIANS_FOR_MINOR_THREAT();

	return iRtnValue;
}

/// What is the numerical value of this threat level?
int CvMilitaryAI::GetThreatWeight(ThreatTypes eThreat)
{
	int iRtnValue = 0;

	switch(eThreat)
	{
	case THREAT_MINOR:
		iRtnValue = GC.getAI_MILITARY_THREAT_WEIGHT_MINOR();
		break;
	case THREAT_MAJOR:
		iRtnValue = GC.getAI_MILITARY_THREAT_WEIGHT_MAJOR();
		break;
	case THREAT_SEVERE:
		iRtnValue = GC.getAI_MILITARY_THREAT_WEIGHT_SEVERE();
		break;
	case THREAT_CRITICAL:
		iRtnValue = GC.getAI_MILITARY_THREAT_WEIGHT_CRITICAL();
		break;
	}

	return iRtnValue;
}

/// How many civs are we fighting?
int CvMilitaryAI::GetNumberCivsAtWarWith() const
{
	PlayerTypes eLoopPlayer;
	WarStateTypes eWarState;
	int iRtnValue = 0;

	// Let's figure out if we're at war
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		eLoopPlayer = (PlayerTypes) iPlayerLoop;

		// Is this a player we have relations with?
		if(eLoopPlayer != m_pPlayer->GetID() && m_pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer))
		{
			eWarState = m_pPlayer->GetDiplomacyAI()->GetWarState(eLoopPlayer);
			if(eWarState != NO_WAR_STATE_TYPE)
			{
				iRtnValue++;
			}
		}
	}

	return iRtnValue;
}

/// Which city is in the most danger now?
CvCity* CvMilitaryAI::GetMostThreatenedCity(int iOrder)
{
	// slewis - this is slow, but I did it quickly!

	FFastVector<CvCity*> m_apCities;
	m_apCities.push_back_copy(NULL, iOrder + 1);

	for(int iCycle = 0; iCycle < iOrder + 1; iCycle++)
	{
		CvCity* pCity = NULL;
		int iHighestThreatValue = 0;

		CvCity* pLoopCity;
		int iLoopCity = 0;
		for(pLoopCity = m_pPlayer->firstCity(&iLoopCity); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoopCity))
		{
			bool bCityAlreadyExamined = false;
			for(uint ui = 0; ui < m_apCities.size(); ui++)
			{
				if(pLoopCity == m_apCities[ui])
				{
					bCityAlreadyExamined = true;
					break;
				}
			}
			if(bCityAlreadyExamined)
			{
				continue;
			}

			int iThreatValue = pLoopCity->getThreatValue();
			iThreatValue = iThreatValue * pLoopCity->getPopulation();

			if(pLoopCity->isCapital())
			{
				iThreatValue = (iThreatValue * GC.getAI_MILITARY_CITY_THREAT_WEIGHT_CAPITAL()) / 100;
			}

			if(iThreatValue > iHighestThreatValue)
			{
				pCity = pLoopCity;
				iHighestThreatValue = iThreatValue;
			}
		}

		if(pCity)
		{
			m_apCities[iCycle] = pCity;
		}
		else
		{
			// we didn't find a city, so bail
			break;
		}
	}

	return m_apCities[iOrder];
}

/// How big is our military compared to the recommended size?
int CvMilitaryAI::GetPercentOfRecommendedMilitarySize() const
{
	if(m_iRecommendedMilitarySize <= 0)
	{
		return 100;
	}
	else
	{
		return m_iNumLandUnits * 100 / m_iRecommendedMilitarySize;
	}
}

/// Log all potential attacks
void CvMilitaryAI::LogAttackTargets(AIOperationTypes eAIOperationType, PlayerTypes eEnemy, CvWeightedVector<CvMilitaryTarget, SAFE_ESTIMATE_NUM_CITIES* 10, true>& weightedTargetList)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strTemp;
		CvString playerName;
		CvString strLogName;

		// Find the name of this civ
		playerName = m_pPlayer->getCivilizationShortDescription();

		// Open the log file
		FILogFile* pLog;
		if(GC.getPlayerAndCityAILogSplit())
		{
			strLogName = "OperationalAILog_" + playerName + ".csv";
		}
		else
		{
			strLogName = "OperationalAILog.csv";
		}
		pLog = LOGFILEMGR.GetLog(strLogName, FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";
		if(eAIOperationType == AI_OPERATION_BASIC_CITY_ATTACK)
		{
			strBaseString += "Basic Attack, ";
		}
		else if(eAIOperationType == AI_OPERATION_SNEAK_CITY_ATTACK)
		{
			strBaseString += "Sneak Attack, ";
		}
		else if(eAIOperationType == AI_OPERATION_PURE_NAVAL_CITY_ATTACK)
		{
			strBaseString += "Pure Naval Attack, ";
		}
		else
		{
			strBaseString += "City State Attack, ";
		}
		strBaseString += GET_PLAYER(eEnemy).getCivilizationShortDescription();
		strBaseString += ", ";

		// Dump out the weight of each buildable item
		for(int iI = 0; iI < weightedTargetList.size(); iI++)
		{
			CvMilitaryTarget target = weightedTargetList.GetElement(iI);
			int iWeight = weightedTargetList.GetWeight(iI);
			strTemp.Format("Target: %s, Muster: %s, %d, Distance: %d", target.m_pTargetCity->getName().GetCString(), target.m_pMusterCity->getName().GetCString(), iWeight, target.m_iPathLength);
			strOutBuf = strBaseString + strTemp;
			if(target.m_bAttackBySea)
			{
				strOutBuf += ", Sea";
			}
			else
			{
				strOutBuf += ", Land";
			}
			pLog->Msg(strOutBuf);
		}
	}
}

/// Log chosen attack
void CvMilitaryAI::LogChosenTarget(AIOperationTypes eAIOperationType, PlayerTypes eEnemy, CvMilitaryTarget& target)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strTemp;
		CvString playerName;
		CvString strLogName;

		// Find the name of this civ and city
		playerName = m_pPlayer->getCivilizationShortDescription();

		// Open the log file
		FILogFile* pLog;
		if(GC.getPlayerAndCityAILogSplit())
		{
			strLogName = "OperationalAILog_" + playerName + ".csv";
		}
		else
		{
			strLogName = "OperationalAILog.csv";
		}
		pLog = LOGFILEMGR.GetLog(strLogName, FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";
		if(eAIOperationType == AI_OPERATION_BASIC_CITY_ATTACK)
		{
			strBaseString += "Basic Attack, ";
		}
		else if(eAIOperationType == AI_OPERATION_SNEAK_CITY_ATTACK)
		{
			strBaseString += "Sneak Attack, ";
		}
		else if(eAIOperationType == AI_OPERATION_PURE_NAVAL_CITY_ATTACK)
		{
			strBaseString += "Pure Naval Attack, ";
		}
		else
		{
			strBaseString += "City State Attack, ";
		}
		strBaseString += GET_PLAYER(eEnemy).getCivilizationShortDescription();
		strBaseString += ", ";

		strTemp.Format("CHOSEN: %s, Muster: %s", target.m_pTargetCity->getName().GetCString(), target.m_pMusterCity->getName().GetCString());
		strOutBuf = strBaseString + strTemp;
		if(target.m_bAttackBySea)
		{
			strOutBuf += ", Sea";
		}
		else
		{
			strOutBuf += ", Land";
		}
		pLog->Msg(strOutBuf);
	}
}

/// Log it if we issue a DOW
void CvMilitaryAI::LogDeclarationOfWar(PlayerTypes eOpponent)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString opponentName;
		CvString playerName;
		CvString strTemp;
		FILogFile* pLog;

		// Open the right file
		playerName = GetPlayer()->getCivilizationShortDescription();
		opponentName = GET_PLAYER(eOpponent).getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";

		// Strategy Info
		strTemp.Format("Declared War on: %s", opponentName.GetCString());
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		LogMilitarySummaryMessage(strTemp);
	}
}

/// Log it if we die
void CvMilitaryAI::LogCivilizationDestroyed()
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString playerName;
		CvString strTemp;
		FILogFile* pLog;

		// Open the right file
		playerName = GetPlayer()->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";

		// Strategy Info
		strTemp.Format("DESTROYED!");
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		LogMilitarySummaryMessage(strTemp);
	}
}

/// Log it if we capture a city
void CvMilitaryAI::LogCityCaptured(CvCity* pCity, PlayerTypes eOldOwner)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strPlayerName;
		CvString strOldOwnerName;
		CvString strCityName;
		CvString strTemp;
		FILogFile* pLog;

		// Open the right file
		strPlayerName = GetPlayer()->getCivilizationShortDescription();
		strOldOwnerName = GET_PLAYER(eOldOwner).getCivilizationShortDescription();
		strCityName = pCity->getName();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(strPlayerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += strPlayerName + ", ";

		// Strategy Info
		strTemp = "Captured: " + strCityName + ", ";
		strTemp += "From: " + strOldOwnerName;
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		LogMilitarySummaryMessage(strTemp);
	}
}

/// Log it if we raze a city
void CvMilitaryAI::LogCityRazed(CvCity* pCity, PlayerTypes eOldOwner)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strPlayerName;
		CvString strOldOwnerName;
		CvString strCityName;
		CvString strTemp;
		FILogFile* pLog;

		// Open the right file
		strPlayerName = GetPlayer()->getCivilizationShortDescription();
		strOldOwnerName = GET_PLAYER(eOldOwner).getCivilizationShortDescription();
		strCityName = pCity->getName();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(strPlayerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += strPlayerName + ", ";

		// Strategy Info
		strTemp = "Razed: " + strCityName + ", ";
		strTemp += "From: " + strOldOwnerName;
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		LogMilitarySummaryMessage(strTemp);
	}
}

/// Log it if we make peace
void CvMilitaryAI::LogPeace(PlayerTypes eOpponent)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strOpponentName;
		CvString strPlayerName;
		CvString strTemp;
		FILogFile* pLog;

		// Open the right file
		strPlayerName = GetPlayer()->getCivilizationShortDescription();
		strOpponentName = GET_PLAYER(eOpponent).getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(strPlayerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += strPlayerName + ", ";

		// Strategy Info
		strTemp.Format("Made peace with: %s", strOpponentName.GetCString());
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		LogMilitarySummaryMessage(strTemp);
	}
}

/// Log it if we make peace
void CvMilitaryAI::LogPeace(TeamTypes eOpponentTeam)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strOpponentName;
		CvString strPlayerName;
		CvString strTemp;
		FILogFile* pLog;

		// Open the right file
		strPlayerName = GetPlayer()->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(strPlayerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += strPlayerName + ", ";

		// Collect the names of the players on the team
		for(int iPlayer = 0; iPlayer < MAX_PLAYERS; ++iPlayer)
		{
			CvPlayer& kPlayer = GET_PLAYER((PlayerTypes) iPlayer);
			if(kPlayer.isAlive() && kPlayer.getTeam() == eOpponentTeam)
			{
				if(strOpponentName.GetLength() != 0)
					strOpponentName += ", ";

				strOpponentName += kPlayer.getCivilizationShortDescription();
			}
		}
		// Strategy Info
		strTemp.Format("Made peace with team: %d (%s)", (int)eOpponentTeam, strOpponentName.GetCString());
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		LogMilitarySummaryMessage(strTemp);
	}
}


/// Log that a unit is being scrapped because of the deficit checks
void CvMilitaryAI::LogDeficitScrapUnit(UnitHandle pUnit)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strTemp;
		CvString playerName;
		FILogFile* pLog;

		// Open the right file
		playerName = m_pPlayer->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		strOutBuf.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strOutBuf += playerName + ", ";
		strTemp.Format("Scrapping %s, X: %d, Y: %d, ", pUnit->getUnitInfo().GetDescription(), pUnit->getX(), pUnit->getY());
		strOutBuf += strTemp;
		strOutBuf += "by DoDeficit(), , ";   //extra space so format is consistent with LogScrapUnit()
		if(pUnit->getDomainType() == DOMAIN_LAND)
		{
			strTemp.Format("Num Land Units: %d, In Armies %d, Rec Size: %d, ", m_iNumLandUnits, m_iNumLandUnitsInArmies, m_iRecommendedMilitarySize);
		}
		else
		{
			strTemp.Format("Num Naval Units: %d, In Armies %d, ", m_iNumNavalUnits, m_iNumNavalUnitsInArmies);
		}
		strOutBuf += strTemp;
		pLog->Msg(strOutBuf);
	}
}

// PRIVATE METHODS

/// Compute data we need later to make decisions during the turn processing
void CvMilitaryAI::UpdateBaseData()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("UpdateBaseData, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	// Count how many Military Units I have right now
	CvUnit* pLoopUnit;
	int iLoop;

	m_iNumLandUnits = 0;
	m_iNumRangedLandUnits = 0;
	m_iNumMobileLandUnits = 0;
	m_iNumAirUnits = 0;
	m_iNumAntiAirUnits = 0;
	m_iNumMeleeLandUnits = 0;
	m_iNumNavalUnits = 0;
	m_iNumLandUnitsInArmies = 0;
	m_iNumNavalUnitsInArmies = 0;

	const bool bSPArmy = SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv();
	const bool bWarArmies = UsesWarArmies();
	const int iArmor = bSPArmy ? GC.getInfoTypeForString("UNITCOMBAT_ARMOR", true) : -1;
	for(pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		// Don't count civilians or exploration units
		if (!pLoopUnit->IsCanAttack())
			continue;

		if (pLoopUnit->getDomainType() == DOMAIN_LAND)
		{
			const SPLandRole role = bSPArmy ? GetSPLandRole(*pLoopUnit, iArmor) : SP_OTHER;
			if(bSPArmy && role == SP_OTHER)
				continue;

			m_iNumLandUnits++;
			if(pLoopUnit->getArmyID() != FFreeList::INVALID_INDEX || (bWarArmies && CvCivArmies::IsCommanded(*pLoopUnit)))
			{
				m_iNumLandUnitsInArmies++;
			}

			if(bSPArmy)
			{
				if(role == SP_ANTIAIR)
					m_iNumAntiAirUnits++;
				else if(role == SP_MOBILE)
					m_iNumMobileLandUnits++;
				else if(role == SP_RANGED)
					m_iNumRangedLandUnits++;
				else
					m_iNumMeleeLandUnits++;
			}
			else if (pLoopUnit->IsCanAttackRanged())
			{
				m_iNumRangedLandUnits++;
			}
			else if (pLoopUnit->canIntercept())
			{
				// I'm an anti-air unit
				m_iNumAntiAirUnits++;
			}
			else if (pLoopUnit->getUnitInfo().GetMoves() > 2)
			{
				m_iNumMobileLandUnits++;
			}
			else
			{
				m_iNumMeleeLandUnits++;
			}
		}
		else if (pLoopUnit->getDomainType() == DOMAIN_SEA)
		{
			m_iNumNavalUnits++;

			if(pLoopUnit->getArmyID() != FFreeList::INVALID_INDEX || (bWarArmies && CvCivArmies::IsCommanded(*pLoopUnit)))
			{
				m_iNumNavalUnitsInArmies++;
			}
		}
		else if (pLoopUnit->getDomainType() == DOMAIN_AIR)
		{
			m_iNumAirUnits++;
		}
		
	}

	float fMultiplier;
	int iNumUnitsWanted = 0;
	bool bNavalMap = false;
	EconomicAIStrategyTypes eStrategyNavalMap = (EconomicAIStrategyTypes) GC.getInfoTypeForString("ECONOMICAISTRATEGY_NAVAL_MAP");
	if (m_pPlayer->GetEconomicAI()->IsUsingStrategy(eStrategyNavalMap))
	{
		bNavalMap = true;
	}
	int iFlavorOffense = m_pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_OFFENSE"));
	int iFlavorDefense = m_pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_DEFENSE"));

#if defined(MOD_AI_SMART_V3)
	// This value will be between 10 and 100 based on highest threat without Xml values altered.
	int threatBase = MOD_AI_SMART_V3 ? GetThreatWeight(m_pPlayer->GetMilitaryAI()->GetHighestThreat()) * 10 : m_pPlayer->GetMilitaryAI()->GetHighestThreat();
	// Result value will be really between 0.5 and 1.5 this time!
	fMultiplier = (float)0.40 + (((float)(threatBase + iFlavorOffense + iFlavorDefense)) / (float)100.0);
#else
	// Scale up or down based on true threat level and a bit by flavors (multiplier should range from about 0.5 to about 1.5)
	fMultiplier = (float)0.40 + (((float)(m_pPlayer->GetMilitaryAI()->GetHighestThreat() + iFlavorOffense + iFlavorDefense)) / (float)100.0);
#endif

	// first get the number of defenders that we think we need

	// Start with 3, to protect the capital
	iNumUnitsWanted = GC.getAI_STRATEGY_DEFEND_MY_LANDS_BASE_UNITS();

	// 1 Unit per City & 1 per Settler
	iNumUnitsWanted += (int)(m_pPlayer->getNumCities() * /*1.0*/ GC.getAI_STRATEGY_DEFEND_MY_LANDS_UNITS_PER_CITY());
	iNumUnitsWanted += m_pPlayer->GetNumUnitsWithUnitAI(UNITAI_SETTLE, true);

#if defined(MOD_AI_SMART_V3)
	// The maintenance multiplier applies to the reserves, and with the new war AI also to the strike forces.
	// It is independent of the flat difficulty bonus used by the original AI.
	const int iMilitaryScale = MOD_AI_SMART_V3 ? 200 - GC.getGame().getHandicapInfo().getAIUnitCostPercent() : 100;
	iNumUnitsWanted = (iNumUnitsWanted * iMilitaryScale) / 100;
#endif
	m_iMandatoryReserveSize = (int)((float)iNumUnitsWanted * fMultiplier);

	// add in a few for the difficulty level (all above Chieftain are boosted)
#if defined(MOD_AI_SMART_V3)
	const int iDifficulty = MOD_AI_SMART_V3 ? 0 : max(0,GC.getGame().getHandicapInfo().GetID() - 1);
#else
	int iDifficulty = max(0,GC.getGame().getHandicapInfo().GetID() - 1);
#endif
	m_iMandatoryReserveSize += iDifficulty;

	m_iMandatoryReserveSize = max(1,m_iMandatoryReserveSize);

	// now we add in the strike forces we think we will need
	if(m_pPlayer->isMinorCiv())
	{
		m_iMandatoryReserveSize = max(1,m_iMandatoryReserveSize/2);
		iNumUnitsWanted = 0;
	}
	else
	{
		iNumUnitsWanted = 7; // size of a basic attack

		// if we are going for conquest we want at least one more task force
		bool bConquestGrandStrategy = false;
		AIGrandStrategyTypes eConquestGrandStrategy = (AIGrandStrategyTypes) GC.getInfoTypeForString("AIGRANDSTRATEGY_CONQUEST");
		if(eConquestGrandStrategy != NO_AIGRANDSTRATEGY)
		{
			if(m_pPlayer->GetGrandStrategyAI()->GetActiveGrandStrategy() == eConquestGrandStrategy)
			{
				bConquestGrandStrategy = true;
			}
		}
#if defined(MOD_AI_SMART_V3)
		if(!MOD_AI_SMART_V3 && bConquestGrandStrategy)
#else
		if(bConquestGrandStrategy)
#endif
		{
			iNumUnitsWanted *= 2;
		}

		// add in a few more if the player is bold
		iNumUnitsWanted += m_pPlayer->GetDiplomacyAI()->GetBoldness();

#if defined(MOD_AI_SMART_V3)
		if (!MOD_AI_SMART_V3)
		{
#endif
		// add in more if we are playing on a high difficulty
		iNumUnitsWanted += iDifficulty;

		iNumUnitsWanted = (int)((float)iNumUnitsWanted * fMultiplier);
#if defined(MOD_AI_SMART_V3)
		}
#endif

#if defined(MOD_AI_SMART_V3)
		if (MOD_AI_SMART_V3)
		{
			iNumUnitsWanted = (iNumUnitsWanted * (SP_SMART_WAR_AI_ON ? iMilitaryScale : iDifficulty)) / 125;

			iNumUnitsWanted = (int)((float)iNumUnitsWanted * fMultiplier);

			iNumUnitsWanted += m_iMandatoryReserveSize;

			if(bConquestGrandStrategy)
			{
				iNumUnitsWanted = (iNumUnitsWanted * 3) / 2;
			}
		}
#endif
		iNumUnitsWanted = max(1,iNumUnitsWanted);
	}

	if (bNavalMap)
	{
		iNumUnitsWanted *= 2;
		iNumUnitsWanted /= 3;
		m_iMandatoryReserveSize *= 2;
		m_iMandatoryReserveSize /= 3;
	}

#if defined(MOD_AI_SMART_V3)
	if (!MOD_AI_SMART_V3) iNumUnitsWanted += m_iMandatoryReserveSize;
	m_iRecommendedMilitarySize = iNumUnitsWanted;
#else
	m_iRecommendedMilitarySize = m_iMandatoryReserveSize + iNumUnitsWanted;
#endif
}

/// Update how we're doing on defensive units and pass the recommended navy size to this turn's operations
int CvMilitaryAI::UpdateDefenseState()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("UpdateDefenseState, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	// Committed units cannot fill the home reserve, but already count towards
	// the national strike force. Subtract them only for the critical check.
	const bool bSPArmy = SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv();
	const int iReserveUnits = bSPArmy ? m_iNumLandUnits - m_iNumLandUnitsInArmies : m_iNumLandUnits;
	const int iNavalUnitsNotInArmies = m_iNumNavalUnits;

	if(iReserveUnits < m_iMandatoryReserveSize)
	{
		m_eLandDefenseState = DEFENSE_STATE_CRITICAL;
	}
	else if(m_iNumLandUnits < m_iRecommendedMilitarySize)
	{
		m_eLandDefenseState = DEFENSE_STATE_NEEDED;
	}
	else if(m_iNumLandUnits < m_iRecommendedMilitarySize * 5 / 4)
	{
		m_eLandDefenseState = DEFENSE_STATE_NEUTRAL;
	}
	else
	{
		m_eLandDefenseState = DEFENSE_STATE_ENOUGH;
	}

	int iNavySize = MilitaryAIHelpers::ComputeRecommendedNavySize(m_pPlayer);
	m_iNavyReserve = iNavySize;

	if(iNavalUnitsNotInArmies <= (iNavySize / 2))
	{
		m_eNavalDefenseState = DEFENSE_STATE_CRITICAL;
	}
	else if(iNavalUnitsNotInArmies <= iNavySize)
	{
		m_eNavalDefenseState = DEFENSE_STATE_NEEDED;
	}
	else if(iNavalUnitsNotInArmies <= iNavySize * 5 / 4)
	{
		m_eNavalDefenseState = DEFENSE_STATE_NEUTRAL;
	}
	else
	{
		m_eNavalDefenseState = DEFENSE_STATE_ENOUGH;
	}
	return iNavySize;
}

/// Count up barbarian camps and units visible to us
void CvMilitaryAI::ScanForBarbarians()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("ScanForBarbarians, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	int iPlotLoop;
	CvPlot* pPlot;

	m_iBarbarianCampCount = 0;
	m_iVisibleBarbarianCount = 0;

	TeamTypes eTeam = m_pPlayer->getTeam();

	// Look at revealed Barbarian camps and visible units
	for(iPlotLoop = 0; iPlotLoop < GC.getMap().numPlots(); iPlotLoop++)
	{
		pPlot = GC.getMap().plotByIndexUnchecked(iPlotLoop);

		if(pPlot->isRevealed(eTeam))
		{
			if(pPlot->getImprovementType() == GC.getBARBARIAN_CAMP_IMPROVEMENT())
			{
				m_iBarbarianCampCount++;

				// Count it as 10 camps if sitting inside our territory, that is annoying!
				if(pPlot->getOwner() == m_pPlayer->GetID())
				{
					m_iBarbarianCampCount += 9;
				}

				// See how close it is to each of our cities, if less than 10 tiles, treat it as 5 camps
				else
				{
					int iTolerableDistance = 10;
					int iCityLoop;
					CvCity *pLoopCity;
					for(pLoopCity = m_pPlayer->firstCity(&iCityLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iCityLoop))
					{
						if (pLoopCity)
						{
							int iDist = plotDistance(pLoopCity->getX(), pLoopCity->getY(), pPlot->getX(), pPlot->getY());
							if (iDist < iTolerableDistance)
							{
								m_iBarbarianCampCount += 4;
								break;
							}
						}
					}
				}
			}
		}

		if(pPlot->isVisible(eTeam))
		{
			if(pPlot->plotCount(NULL, -1, -1, BARBARIAN_PLAYER, BARBARIAN_TEAM))
			{
				m_iVisibleBarbarianCount++;
			}
		}
	}
}

/// See if the threats we are facing have changed
void CvMilitaryAI::UpdateThreats()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("UpdateThreats, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	ThreatTypes eMilitaryThreatType;

	PlayerTypes eLoopPlayer;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		eLoopPlayer = (PlayerTypes) iPlayerLoop;

		// Is this a player we have relations with?
		if(eLoopPlayer != m_pPlayer->GetID() && m_pDiplomacyAI->IsPlayerValid(eLoopPlayer))
		{
			eMilitaryThreatType = m_pDiplomacyAI->GetMilitaryThreat(eLoopPlayer);
			if(eMilitaryThreatType != m_paeLastTurnMilitaryThreat[eLoopPlayer])
			{
				// Change in threat level
				if(eMilitaryThreatType > m_paeLastTurnMilitaryThreat[eLoopPlayer])
				{
					ThreatIncrease(eMilitaryThreatType, (ThreatTypes)m_paeLastTurnMilitaryThreat[eLoopPlayer]);
				}
				else
				{
					ThreatDecrease(eMilitaryThreatType, (ThreatTypes)m_paeLastTurnMilitaryThreat[eLoopPlayer]);
				}

				// Save off new value
				m_paeLastTurnMilitaryThreat[eLoopPlayer] = eMilitaryThreatType;
			}
		}
	}
}

/// Respond to an increased threat
void CvMilitaryAI::ThreatIncrease(ThreatTypes eNewThreat, ThreatTypes eOldThreat)
{
	// Subtract off old threat
	m_iTotalThreatWeight -= GetThreatWeight(eOldThreat);

	// Add on new threat
	m_iTotalThreatWeight += GetThreatWeight(eNewThreat);

	// FUTURE: Add anything else we'd like to do to individually handle new threats from a single power
}

/// React to a decreased in threat
void CvMilitaryAI::ThreatDecrease(ThreatTypes eNewThreat, ThreatTypes eOldThreat)
{
	// Subtract off old threat
	m_iTotalThreatWeight -= GetThreatWeight(eOldThreat);

	// Add on new threat
	m_iTotalThreatWeight += GetThreatWeight(eNewThreat);

	// FUTURE: Add anything else we'd like to do to individually handle diminishing threats from a single power
}

/// See if the wars we are fighting have changed status
void CvMilitaryAI::UpdateWars()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("UpdateWars, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	WarStateTypes eWarState;

	PlayerTypes eLoopPlayer;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		eLoopPlayer = (PlayerTypes) iPlayerLoop;

		// Is this a player we have relations with?
		if(eLoopPlayer != m_pPlayer->GetID() && m_pDiplomacyAI->IsPlayerValid(eLoopPlayer))
		{
			eWarState = m_pDiplomacyAI->GetWarState(eLoopPlayer);
			if(eWarState != m_paeLastTurnWarState[eLoopPlayer])
			{
				WarStateChange(eLoopPlayer, eWarState, (WarStateTypes)m_paeLastTurnWarState[eLoopPlayer]);

				// Save off new value
				m_paeLastTurnWarState[eLoopPlayer] = eWarState;
			}
		}
	}
}

/// Respond to a change in war state
void CvMilitaryAI::WarStateChange(PlayerTypes ePlayer, WarStateTypes eNewWarState, WarStateTypes eOldWarState)
{
	LogWarStateChange(ePlayer, eNewWarState, eOldWarState);
}

/// Start or stop military strategies to get flavors set properly
void CvMilitaryAI::UpdateMilitaryStrategies(const SPMilitaryPlan& plan)
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("UpdateMilitaryStrategies, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	const bool planned = plan.phase != SPMilitaryPlan::LEGACY;
	const bool shortArmy = m_eLandDefenseState >= DEFENSE_STATE_NEEDED;
	int rangedDemand = 0;
	int mobileDemand = 0;
	if(planned)
	{
		const int ranged = m_pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_RANGED"));
		const int mobile = m_pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_MOBILE"));
		rangedDemand = plan.RoleDemand(ranged, m_iNumRangedLandUnits, m_iNumMeleeLandUnits, false, shortArmy);
		mobileDemand = plan.RoleDemand(mobile, m_iNumMobileLandUnits, m_iNumMeleeLandUnits, true, shortArmy);
	}

	int iStrategiesLoop = 0;

	// Loop through all strategies
	for(iStrategiesLoop = 0; iStrategiesLoop < GetMilitaryAIStrategies()->GetNumMilitaryAIStrategies(); iStrategiesLoop++)
	{
		MilitaryAIStrategyTypes eStrategy = (MilitaryAIStrategyTypes) iStrategiesLoop;
		CvMilitaryAIStrategyXMLEntry* pStrategy = GetMilitaryAIStrategies()->GetEntry(iStrategiesLoop);

		if(pStrategy == NULL)	// Can have holes in the list
			continue;

		// Minor Civs can't run some Strategies
		if(GetPlayer()->isMinorCiv() && pStrategy->IsNoMinorCivs())
			continue;

		// Some strategies ONLY for Minor Civs
		if(!GetPlayer()->isMinorCiv() && pStrategy->IsOnlyMinorCivs())
			continue;

		bool bTestStrategyStart = true;

		// Do we already have this Strategy adopted?
		if(IsUsingStrategy(eStrategy))
			bTestStrategyStart = false;

		else
		{
			// Has the prereq Tech necessary?
			if(pStrategy->GetTechPrereq() != NO_TECH && !GET_TEAM(GetPlayer()->getTeam()).GetTeamTechs()->HasTech((TechTypes) pStrategy->GetTechPrereq()))
			{
				bTestStrategyStart = false;
			}

			// Has the Tech which obsoletes this Strategy?
			if(bTestStrategyStart && pStrategy->GetTechObsolete() != NO_TECH && GET_TEAM(GetPlayer()->getTeam()).GetTeamTechs()->HasTech((TechTypes) pStrategy->GetTechObsolete()))
			{
				bTestStrategyStart = false;
			}

			// Not time to check this yet?
			if(GC.getGame().getGameTurn() < pStrategy->GetFirstTurnExecuted())
			{
				bTestStrategyStart = false;
			}
		}

		bool bTestStrategyEnd = false;

		// Strategy is active, check to see if we should even try to disable it
		if(IsUsingStrategy(eStrategy))
		{
			if(pStrategy->GetCheckTriggerTurnCount() > 0)
			{
				// Is it a turn where we want to check to see if this Strategy is maintained?
				if((GC.getGame().getGameTurn() - GetTurnStrategyAdopted(eStrategy)) % pStrategy->GetCheckTriggerTurnCount() == 0)
					bTestStrategyEnd = true;
			}

			if(bTestStrategyEnd && pStrategy->GetMinimumNumTurnsExecuted() > 0)
			{
				// Has the minimum # of turns passed for this Strategy?
				if(GC.getGame().getGameTurn() < GetTurnStrategyAdopted(eStrategy) + pStrategy->GetMinimumNumTurnsExecuted())
					bTestStrategyEnd = false;
			}
		}

		// A treaty should release stale wartime production pressure immediately.
		// A genuine home shortfall will still pass the ordinary defense test.
		if(plan.phase == SPMilitaryPlan::RECOVERY && IsUsingStrategy(eStrategy))
		{
			const CvString name = pStrategy->GetType();
			if(name == "MILITARYAISTRATEGY_EMPIRE_DEFENSE" || name == "MILITARYAISTRATEGY_EMPIRE_DEFENSE_CRITICAL" ||
				name == "MILITARYAISTRATEGY_NEED_RANGED_EARLY" || name == "MILITARYAISTRATEGY_WAR_MOBILIZATION" ||
				name == "MILITARYAISTRATEGY_AT_WAR")
				bTestStrategyEnd = true;
		}

		// Check Strategy Triggers
		// Functionality and existence of specific Strategies is hardcoded here, but data is stored in XML so it's easier to modify

		if(bTestStrategyStart || bTestStrategyEnd)
		{
			bool bStrategyShouldBeActive = false;

			// Has the Tech which obsoletes this Strategy? If so, Strategy should be deactivated regardless of other factors
			if(pStrategy->GetTechObsolete() != NO_TECH && GET_TEAM(GetPlayer()->getTeam()).GetTeamTechs()->HasTech((TechTypes) pStrategy->GetTechObsolete()))
			{
				bStrategyShouldBeActive = false;
			}

			// Strategy isn't obsolete, so test triggers as normal
			else
			{
				CvString strStrategyName = (CvString) pStrategy->GetType();

				// Check all of the Strategy Triggers
				if(strStrategyName == "MILITARYAISTRATEGY_ENOUGH_MILITARY_UNITS")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EnoughMilitaryUnits(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_EMPIRE_DEFENSE")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EmpireDefense(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_EMPIRE_DEFENSE_CRITICAL")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EmpireDefenseCritical(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_ENOUGH_NAVAL_UNITS")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EnoughNavalUnits(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_NAVAL_UNITS")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_NeedNavalUnits(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_NAVAL_UNITS_CRITICAL")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_NeedNavalUnitsCritical(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_WAR_MOBILIZATION")
					bStrategyShouldBeActive = plan.phase != SPMilitaryPlan::RECOVERY && MilitaryAIHelpers::IsTestStrategy_WarMobilization(eStrategy, m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_AT_WAR")
					bStrategyShouldBeActive = plan.phase != SPMilitaryPlan::RECOVERY && MilitaryAIHelpers::IsTestStrategy_AtWar(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_MINOR_CIV_GENERAL_DEFENSE")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_MinorCivGeneralDefense();
				else if(strStrategyName == "MILITARYAISTRATEGY_MINOR_CIV_THREAT_ELEVATED")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_MinorCivThreatElevated(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_MINOR_CIV_THREAT_CRITICAL")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_MinorCivThreatCritical(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_ERADICATE_BARBARIANS")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EradicateBarbarians(eStrategy, m_pPlayer, m_iBarbarianCampCount, m_iVisibleBarbarianCount);
				else if(strStrategyName == "MILITARYAISTRATEGY_WINNING_WARS")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_WinningWars(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_LOSING_WARS")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_LosingWars(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_RANGED")
					bStrategyShouldBeActive = planned ? rangedDemand < 0 : MilitaryAIHelpers::IsTestStrategy_NeedRangedUnits(m_pPlayer, m_iNumRangedLandUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_ENOUGH_RANGED")
					bStrategyShouldBeActive = planned ? rangedDemand > 0 : MilitaryAIHelpers::IsTestStrategy_EnoughRangedUnits(m_pPlayer, m_iNumRangedLandUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_RANGED_EARLY")
					bStrategyShouldBeActive = planned ? (plan.phase == SPMilitaryPlan::PREPARE && rangedDemand < 0) :
						MilitaryAIHelpers::IsTestStrategy_NeedRangedDueToEarlySneakAttack(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_MOBILE")
					bStrategyShouldBeActive = planned ? mobileDemand < 0 : MilitaryAIHelpers::IsTestStrategy_NeedMobileUnits(m_pPlayer, m_iNumMobileLandUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_ENOUGH_MOBILE")
					bStrategyShouldBeActive = planned ? mobileDemand > 0 : MilitaryAIHelpers::IsTestStrategy_EnoughMobileUnits(m_pPlayer, m_iNumMobileLandUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_AIR")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_NeedAirUnits(m_pPlayer, m_iNumAirUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_ENOUGH_AIR")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EnoughAirUnits(m_pPlayer, m_iNumAirUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_NUKE")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_NeedANuke(m_pPlayer);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_ANTIAIR")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_NeedAntiAirUnits(m_pPlayer, m_iNumAntiAirUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_ENOUGH_ANTIAIR")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_EnoughAntiAirUnits(m_pPlayer, m_iNumAntiAirUnits, m_iNumMeleeLandUnits);
				else if(strStrategyName == "MILITARYAISTRATEGY_NEED_AIR_CARRIER")
					bStrategyShouldBeActive = MilitaryAIHelpers::IsTestStrategy_NeedAirCarriers(m_pPlayer);

				// Never found it?  Assume it is scenario-specific and should be on unless disabled by Lua hook
				else
				{
					bStrategyShouldBeActive = true;
				}

				// Check Lua hook
				ICvEngineScriptSystem1* pkScriptSystem = gDLL->GetScriptSystem();
				if(pkScriptSystem && bStrategyShouldBeActive)
				{
					CvLuaArgsHandle args;
					args->Push(iStrategiesLoop);
					args->Push(m_pPlayer->GetID());

					// Attempt to execute the game events.
					// Will return false if there are no registered listeners.
					bool bResult = false;
					if(LuaSupport::CallTestAll(pkScriptSystem, "MilitaryStrategyCanActivate", args.get(), bResult))
					{
						// Check the result.
						if(bResult == false)
						{
							bStrategyShouldBeActive = false;
						}
					}
				}
			}

			// This variable keeps track of whether or not we should be doing something (i.e. Strategy is active now but should be turned off, OR Strategy is inactive and should be enabled)
			bool bAdoptOrEndStrategy = false;

			// Strategy should be on, and if it's not, turn it on
			if(bStrategyShouldBeActive)
			{
				if(bTestStrategyStart)
					bAdoptOrEndStrategy = true;
				else if(bTestStrategyEnd)
					bAdoptOrEndStrategy = false;
			}
			// Strategy should be off, and if it's not, turn it off
			else
			{
				if(bTestStrategyStart)
					bAdoptOrEndStrategy = false;
				else if(bTestStrategyEnd)
					bAdoptOrEndStrategy = true;
			}

			// Flavor propagation
			if(bAdoptOrEndStrategy)
			{
#if !defined(MOD_API_EXTENSIONS)
				int iFlavorLoop;
#endif

				// We should adopt this Strategy
				if(bTestStrategyStart)
				{
#if defined(MOD_API_EXTENSIONS)
					UseStrategy(eStrategy, true);
#else
					SetUsingStrategy(eStrategy, true);

					for(iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
					{
						m_aiTempFlavors[iFlavorLoop] = pStrategy->GetPlayerFlavorValue(iFlavorLoop);
					}

					GetPlayer()->GetFlavorManager()->ChangeFlavors(m_aiTempFlavors, true);

					for(iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
					{
						m_aiTempFlavors[iFlavorLoop] = pStrategy->GetCityFlavorValue(iFlavorLoop);
					}

					GetPlayer()->GetFlavorManager()->ChangeFlavors(m_aiTempFlavors, false);

					if(pStrategy->RequiresCitySpecializationUpdate())
						GetPlayer()->GetCitySpecializationAI()->SetSpecializationsDirty(SPECIALIZATION_UPDATE_STRATEGY_NOW_ON);
#endif
				}
				// End the Strategy
				else if(bTestStrategyEnd)
				{
#if defined(MOD_API_EXTENSIONS)
					UseStrategy(eStrategy, false);
#else
					SetUsingStrategy(eStrategy, false);

					for(iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
					{
						m_aiTempFlavors[iFlavorLoop] = -pStrategy->GetPlayerFlavorValue(iFlavorLoop);
					}

					GetPlayer()->GetFlavorManager()->ChangeFlavors(m_aiTempFlavors, true);

					for(iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
					{
						m_aiTempFlavors[iFlavorLoop] = -pStrategy->GetCityFlavorValue(iFlavorLoop);
					}

					GetPlayer()->GetFlavorManager()->ChangeFlavors(m_aiTempFlavors, false);

					if(pStrategy->RequiresCitySpecializationUpdate())
						GetPlayer()->GetCitySpecializationAI()->SetSpecializationsDirty(SPECIALIZATION_UPDATE_STRATEGY_NOW_OFF);
#endif
				}
			}
		}
	}
}

#if defined(MOD_API_EXTENSIONS)
void CvMilitaryAI::UseStrategy(MilitaryAIStrategyTypes eStrategy, bool bUsingStrategy)
{
	CvMilitaryAIStrategyXMLEntry* pStrategy = GetMilitaryAIStrategies()->GetEntry(eStrategy);
	int iChange = bUsingStrategy ? 1 : -1;
			
	SetUsingStrategy(eStrategy, bUsingStrategy);

	for(int iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
	{
		m_aiTempFlavors[iFlavorLoop] = pStrategy->GetPlayerFlavorValue(iFlavorLoop) * iChange;
	}

	GetPlayer()->GetFlavorManager()->ChangeFlavors(m_aiTempFlavors, true);

	for(int iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
	{
		m_aiTempFlavors[iFlavorLoop] = pStrategy->GetCityFlavorValue(iFlavorLoop) * iChange;
	}

	GetPlayer()->GetFlavorManager()->ChangeFlavors(m_aiTempFlavors, false);

	if(pStrategy->RequiresCitySpecializationUpdate())
		GetPlayer()->GetCitySpecializationAI()->SetSpecializationsDirty(bUsingStrategy ? SPECIALIZATION_UPDATE_STRATEGY_NOW_ON : SPECIALIZATION_UPDATE_STRATEGY_NOW_OFF);
}
#endif

/// Do computer players plan sieges of the cities that barbarian kings hold? They do if a mod with kings wants it
bool CvMilitaryAI::PlansBarbarianSieges()
{
	return GC.getBARBARIAN_SIEGES() > 0 && CvBarbarianTribes::IsEnabled();
}

/// Opt in only for an eligible computer realm fighting raging tribes.
bool CvMilitaryAI::UsesTribeCampaign() const
{
#if defined(MOD_GLOBAL_SUZERAIN)
	return m_pPlayer && !m_pPlayer->isHuman() && m_pPlayer->IsProvinceSiegeEnabled() &&
		!GC.getGame().isOption(GAMEOPTION_NO_BARBARIANS) &&
		GC.getGame().isOption(GAMEOPTION_RAGING_BARBARIANS) && PlansBarbarianSieges();
#else
	return false;
#endif
}

// Apply the same priorities to the planning pass and to actual recruitment.
// A ranged slot can also accept an archer; favor a real battery at comparable power.
int CvMilitaryAI::TribeRecruitScore(const CvUnit& unit) const
{
	const int power = unit.GetPower();
	if (!UsesTribeCampaign() || unit.getDomainType() != DOMAIN_LAND) return power;
	const bool battery = unit.IsCanAttackRanged() && (unit.getUnitInfo().GetDefaultUnitAIType() == UNITAI_CITY_BOMBARD ||
		unit.IsCityAttackOnly() || unit.cityAttackModifier() >= 50);
	return battery ? power + power / 2 : power;
}

static const int SP_CITY_GUARD_RADIUS = 3;

/// Is this unit close enough to one of our cities to defend it?
bool CvMilitaryAI::IsAtHome(const CvUnit& kUnit) const
{
	if(kUnit.plot() == NULL)
	{
		return false;
	}
	if(kUnit.plot()->getOwner() == m_pPlayer->GetID())
	{
		return true;
	}
	int iLoop;
	for(const CvCity* pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
	{
		if(plotDistance(pLoopCity->getX(), pLoopCity->getY(), kUnit.getX(), kUnit.getY()) <= SP_CITY_GUARD_RADIUS)
		{
			return true;
		}
	}
	return false;
}

/// Is this one of the troops on land that a siege of barbarians could take from the defense?
static bool IsHomeTroop(const CvUnit& kUnit)
{
	return kUnit.getDomainType() == DOMAIN_LAND && kUnit.IsCanAttack() && kUnit.getArmyID() == FFreeList::INVALID_INDEX && !CvCivArmies::IsCommanded(kUnit) && kUnit.AI_getUnitAIType() != UNITAI_EXPLORE;
}

/// The units (IDs) that do not leave for a siege of barbarians: the garrison of each city, or else the unit that is closest to it. A garrison
/// that belongs to a field army will leave with it, so that city needs somebody else
std::vector<int> CvMilitaryAI::GetCityGuards(bool bFieldArmy) const
{
	std::vector<int> viGuards;
	int iCityLoop;
	for(const CvCity* pLoopCity = m_pPlayer->firstCity(&iCityLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iCityLoop))
	{
		const CvUnit* pGuard = pLoopCity->GetGarrisonedUnit();
		if(pGuard != NULL && (bFieldArmy ? !CvCivArmies::IsFreeToJoin(*pGuard) : CvCivArmies::IsCommanded(*pGuard)))
		{
			pGuard = NULL;
		}
		if(pGuard == NULL)
		{
			int iBestDistance = SP_CITY_GUARD_RADIUS + 1;
			int iUnitLoop;
			for(const CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iUnitLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iUnitLoop))
			{
				const int iDistance = plotDistance(pLoopCity->getX(), pLoopCity->getY(), pLoopUnit->getX(), pLoopUnit->getY());
				if(iDistance < iBestDistance && IsHomeTroop(*pLoopUnit) && (!bFieldArmy || CvCivArmies::IsFreeToJoin(*pLoopUnit)) &&
				        std::find(viGuards.begin(), viGuards.end(), pLoopUnit->GetID()) == viGuards.end())
				{
					pGuard = pLoopUnit;
					iBestDistance = iDistance;
				}
			}
		}
		if(pGuard != NULL)
		{
			viGuards.push_back(pGuard->GetID());
		}
	}
	return viGuards;
}

/// The siege of a barbarian city that is under way, or NULL. There is one at a time
CvAIOperation* CvMilitaryAI::GetBarbarianSiege()
{
	int iOperationID;
	if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_BASIC_CITY_ATTACK, &iOperationID, BARBARIAN_PLAYER) || m_pPlayer->haveAIOperationOfType(AI_OPERATION_NAVAL_ATTACK, &iOperationID, BARBARIAN_PLAYER))
	{
		return m_pPlayer->getAIOperation(iOperationID);
	}
	return NULL;
}

/// The first operation of this type that belongs to a war, or NULL. Sieges of barbarians do not begin and end with wars
CvAIOperation* CvMilitaryAI::FindWarOperation(AIOperationTypes eType)
{
	for(CvAIOperation* pOperation = m_pPlayer->getFirstAIOperation(); pOperation != NULL; pOperation = m_pPlayer->getNextAIOperation())
	{
		if(pOperation->GetOperationType() == eType && !pOperation->IsBarbarianSiege())
		{
			return pOperation;
		}
	}
	return NULL;
}

/// Is this unit free to go against barbarians from this city, as far as we are concerned? Only those who are near on the same land go. Guards stay, and so do
/// the last troops at home. While we are at war, those who are out in the field have other things to do. Ships are always free
bool CvMilitaryAI::IsFreeForBarbarianSiege(const CvUnit& kUnit, const CvPlot* pMusterPlot, const std::vector<int>& viCityGuards, int iSpareLandUnits) const
{
	if (UsesTribeCampaign() && (kUnit.HasProvinceOrder() || kUnit.GetProvinceLevy() >= 0 ||
		kUnit.isDelayedDeath() || kUnit.isCargo() || kUnit.isEmbarked())) return false;
	if(kUnit.getDomainType() != DOMAIN_LAND)
	{
		return true;
	}
	if(pMusterPlot == NULL || kUnit.getArea() != pMusterPlot->getArea() || plotDistance(kUnit.getX(), kUnit.getY(), pMusterPlot->getX(), pMusterPlot->getY()) > 10 || std::find(viCityGuards.begin(), viCityGuards.end(), kUnit.GetID()) != viCityGuards.end())
	{
		return false;
	}
	if(IsAtHome(kUnit))
	{
		return iSpareLandUnits > 0;
	}
	const MilitaryAIStrategyTypes eAtWar = (MilitaryAIStrategyTypes)GC.getInfoTypeForString("MILITARYAISTRATEGY_AT_WAR");
	return eAtWar == NO_MILITARYAISTRATEGY || !m_pabUsingStrategy[eAtWar];
}

/// Is this unit fit for a siege of barbarians? The operation asks the same
static bool IsFitForBarbarianSiege(const CvUnit& kUnit)
{
	return kUnit.getDomainType() == DOMAIN_LAND && kUnit.IsCanAttack() && kUnit.getArmyID() == FFreeList::INVALID_INDEX && kUnit.canRecruitFromTacticalAI()
	       && kUnit.AI_getUnitAIType() != UNITAI_EXPLORE && kUnit.getDropRange() == 0
	       && kUnit.GetCurrHitPoints() >= kUnit.GetMaxHitPoints() * GC.getAI_OPERATIONAL_PERCENT_HEALTH_FOR_OPERATION() / 100
	       && kUnit.GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() < GC.getGame().getGameTurn();
}

/// Only a blow takes a city
static bool CanTakeCity(const CvUnit& kUnit)
{
	return kUnit.getDomainType() == DOMAIN_LAND && kUnit.IsCanAttackWithMove() && !kUnit.isNoCapture();
}

/// How many of the land units at home can go against barbarians? Enough stay for the defense, and at least as many as there are cities
int CvMilitaryAI::GetNumSpareLandUnits(bool bFieldArmy) const
{
	int iUnits = 0;
	int iLoop;
	for(const CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(IsHomeTroop(*pLoopUnit) && IsAtHome(*pLoopUnit) && (!bFieldArmy || CvCivArmies::IsFreeToJoin(*pLoopUnit)))
		{
			iUnits++;
		}
	}
	return max(0, iUnits - max(GetMandatoryReserveSize(), m_pPlayer->getNumCities()));
}

/// The strength of the land units in this army. Ships help, but do not decide a siege
static int GetLandPower(const CvPlayer& kPlayer, CvArmyAI& kArmy)
{
	int iPower = 0;
	for(int iUnitID = kArmy.GetFirstUnitID(); iUnitID != ARMY_NO_UNIT; iUnitID = kArmy.GetNextUnitID())
	{
		const CvUnit* pUnit = kPlayer.getUnit(iUnitID);
		if(pUnit != NULL && pUnit->getDomainType() == DOMAIN_LAND)
		{
			iPower += pUnit->GetPower();
		}
	}
	return iPower;
}

/// Is this place in a formation for a ship?
static bool IsSeaSlot(const CvFormationSlotEntry& kSlot)
{
	switch(kSlot.m_primaryUnitType)
	{
	case UNITAI_ATTACK_SEA:
	case UNITAI_ASSAULT_SEA:
	case UNITAI_RESERVE_SEA:
	case UNITAI_ESCORT_SEA:
	case UNITAI_CARRIER_SEA:
	case UNITAI_ADMIRAL:
		return true;
	default:
		return false;
	}
}

/// Do we have the land units for this formation near this city, and how strong would they be? Those that it cannot do without come first,
/// and the strongest units, as in the operation. pviUnits gets their IDs; they are only good if the answer is yes
bool CvMilitaryAI::FindBarbarianSiegeForce(MultiunitFormationTypes eFormation, const CvPlot* pMusterPlot, int& iPower, std::vector<int>* pviUnits) const
{
	iPower = 0;
	if(pviUnits != NULL)
	{
		pviUnits->clear();
	}
	CvMultiUnitFormationInfo* pkFormation = GC.getMultiUnitFormationInfo(eFormation);
	const bool bFieldArmy = pviUnits != NULL;
	int iSpare = GetNumSpareLandUnits(bFieldArmy);
	if(pkFormation == NULL)
	{
		return false;
	}

	const std::vector<int> viGuards = GetCityGuards(bFieldArmy);
	std::vector<const CvUnit*> vpUnits;
	int iLoop;
	for(const CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(IsFitForBarbarianSiege(*pLoopUnit) && (!bFieldArmy || (CvCivArmies::IsFreeToJoin(*pLoopUnit) &&
		        pLoopUnit->canMove() && !pLoopUnit->TurnProcessed() && !pLoopUnit->isEmbarked())) &&
		        IsFreeForBarbarianSiege(*pLoopUnit, pMusterPlot, viGuards, 1))
		{
			vpUnits.push_back(pLoopUnit);
		}
	}

	int iTakers = 0;
	for(int iPass = 0; iPass < 2; iPass++)
	{
		for(int iSlot = 0; iSlot < pkFormation->getNumFormationSlotEntries(); iSlot++)
		{
			const CvFormationSlotEntry& kSlot = pkFormation->getFormationSlotEntry(iSlot);
			if(kSlot.m_requiredSlot != (iPass == 0) || IsSeaSlot(kSlot))
			{
				continue;
			}
			std::vector<const CvUnit*>::iterator itFound = vpUnits.end();
			for(int iType = 0; iType < 2 && itFound == vpUnits.end(); iType++)
			{
				const UnitAITypes eType = (UnitAITypes)((iType == 0) ? kSlot.m_primaryUnitType : kSlot.m_secondaryUnitType);
				for(std::vector<const CvUnit*>::iterator it = vpUnits.begin(); it != vpUnits.end(); ++it)
				{
					if((*it)->getUnitInfo().GetUnitAIType(eType) && (iSpare > 0 || !IsAtHome(**it)) && (itFound == vpUnits.end() || TribeRecruitScore(**it) > TribeRecruitScore(**itFound)))
					{
						itFound = it;
					}
				}
			}
			if(itFound != vpUnits.end())
			{
				iPower += (*itFound)->GetPower();
				iTakers += CanTakeCity(**itFound) ? 1 : 0;
				iSpare -= IsAtHome(**itFound) ? 1 : 0;
				if(pviUnits != NULL)
				{
					pviUnits->push_back((*itFound)->GetID());
				}
				vpUnits.erase(itFound);
			}
			else if(iPass == 0)
			{
				return false;
			}
		}
	}
	return iTakers >= 2;
}

/// Can our troops walk from this city to a barbarian city? Closed borders can be in the way, which only the path of a unit takes into account
bool CvMilitaryAI::CanReachBarbarianCity(const CvPlot* pMusterPlot, CvPlot* pTargetPlot)
{
	const std::vector<int> viGuards = GetCityGuards();
	int iLoop;
	for(CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		// One of them stands for all
		if(IsFitForBarbarianSiege(*pLoopUnit) && IsFreeForBarbarianSiege(*pLoopUnit, pMusterPlot, viGuards, 1))
		{
			return GC.getIgnoreUnitsPathFinder().DoesPathExist(*pLoopUnit, pLoopUnit->plot(), pTargetPlot, (GC.getBARBARIAN_SIEGE_BY_SEA() > 0) ? 0 : CvUnit::MOVEFLAG_STAY_ON_LAND);
		}
	}
	return false;
}

/// The army for a siege of barbarians: the usual one if there are enough troops, or else a small one. NO_MUFORMATION without either
MultiunitFormationTypes CvMilitaryAI::GetBarbarianSiegeFormation(const CvPlot* pMusterPlot, int* piPower, std::vector<int>* pviUnits) const
{
	const bool bBigger = GC.getGame().getHandicapInfo().GetID() > 4 && !(GC.getMap().GetAIMapHint() & 1);
	const MultiunitFormationTypes aeFormations[] = {MUFORMATION_BIGGER_CITY_ATTACK_FORCE, MUFORMATION_BASIC_CITY_ATTACK_FORCE, MUFORMATION_SMALL_CITY_ATTACK_FORCE};
	int iPower = 0;
	MultiunitFormationTypes eBest = NO_MUFORMATION;
	for(int i = bBigger ? 0 : 1; i < 3 && eBest == NO_MUFORMATION; i++)
	{
		if(FindBarbarianSiegeForce(aeFormations[i], pMusterPlot, iPower, pviUnits))
		{
			eBest = aeFormations[i];
		}
	}
	if(piPower != NULL)
	{
		*piPower = (eBest != NO_MUFORMATION) ? iPower : 0;
	}
	return eBest;
}

/// The strength of a barbarian city with its defenders, in the units of CvUnit::GetPower. Only what we see counts. If we do not see the
/// city, we expect the guards that a tribe always leaves there, each as strong as the average of our own troops
int CvMilitaryAI::GetBarbarianDefense(const CvCity& kCity) const
{
	const TeamTypes eTeam = m_pPlayer->getTeam();
	const int iRange = 5;

	// A unit of the same strength and hit points has this power (strength ^ 1.5, see CvUnitEntry::DoUpdatePower)
	const __int64 iStrength = max(0, kCity.getStrengthValue());
	__int64 iRoot = 0;
	while((iRoot + 1) * (iRoot + 1) <= iStrength)
	{
		iRoot++;
	}
	const bool bVisible = kCity.plot()->isVisible(eTeam);
	const bool campaign = bVisible && UsesTribeCampaign();
	const __int64 iHitPoints = max(0, kCity.GetMaxHitPoints() - (bVisible ? kCity.getDamage() : 0));	// its wounds are only known while we see it
	__int64 iPower = iStrength * iRoot * iHitPoints / (1000 * GC.getMAX_HIT_POINTS());

	int iGuards = 0;
	int iLoop;
	for(const CvUnit* pLoopUnit = GET_PLAYER(BARBARIAN_PLAYER).firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = GET_PLAYER(BARBARIAN_PLAYER).nextUnit(&iLoop))
	{
		const int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), kCity.getX(), kCity.getY());
		// A unit in the city is part of the strength of the city, and falls with it
		if(iDistance == 0 || iDistance > iRange || !pLoopUnit->IsCombatUnit() || pLoopUnit->isEmbarked() || !pLoopUnit->plot()->isVisible(eTeam) || pLoopUnit->isInvisible(eTeam, false))
		{
			continue;
		}
		// Nearby guards count in full. Discount troops beyond their
		// immediate reach, especially slow troops in the outer ring.
		const int reach = campaign ? max(1, pLoopUnit->baseMoves()) + (pLoopUnit->IsCanAttackRanged() ? pLoopUnit->GetRange() : 0) : 0;
		const int weight = campaign && iDistance > max(2, reach) ? max(40, 100 - 20 * (iDistance - reach)) : 100;
		const __int64 defender = (__int64)pLoopUnit->GetPower() * (100 + CvBarbarianTribes::GetCombatModifier(*pLoopUnit, m_pPlayer->GetID())) * pLoopUnit->GetMaxHitPoints() / (100 * GC.getMAX_HIT_POINTS());
		iPower += defender * weight / 100;
		iGuards++;
	}

	if(!bVisible)
	{
		int iExpected = 1;
		const std::vector<CvBarbarianTribes::Tribe>& vTribes = CvBarbarianTribes::GetTribes();
		for(size_t i = 0; i < vTribes.size(); i++)
		{
			if(vTribes[i].iCityID == kCity.GetID())
			{
				iExpected = CvBarbarianTribes::GetGuards(vTribes[i], kCity.GetID());
			}
		}
		__int64 iOwnPower = 0;
		int iOwnUnits = 0;
		for(const CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
		{
			if(pLoopUnit->getDomainType() == DOMAIN_LAND && pLoopUnit->IsCanAttack())
			{
				iOwnPower += pLoopUnit->GetPower();
				iOwnUnits++;
			}
		}
		if(iOwnUnits > 0)
		{
			iPower += max(0, iExpected - iGuards) * iOwnPower / iOwnUnits;
		}
	}
	return (int)min(iPower, (__int64)MAX_INT / 2);
}

/// What a barbarian city is worth to us, in percent of an ordinary one of its size. ScoreTarget knows about capitals and our lost cities
int CvMilitaryAI::GetBarbarianCityValue(const CvCity& kCity) const
{
	int iPercent = 100;
	const std::vector<CvBarbarianTribes::Tribe>& vTribes = CvBarbarianTribes::GetTribes();
	for(size_t i = 0; i < vTribes.size(); i++)
	{
		// The king's own city brings him, and if he keeps what he takes, all his other cities. We only count those that we know
		if(vTribes[i].iCityID == kCity.GetID())
		{
			iPercent = GC.getBARBARIAN_SIEGE_KING_PERCENT();
			for(size_t j = 0; CvBarbarianTribes::KeepsCities() && j < vTribes[i].viHeld.size(); j++)
			{
				const CvCity* pHeld = GET_PLAYER(BARBARIAN_PLAYER).getCity(vTribes[i].viHeld[j]);
				if(pHeld != NULL && pHeld->isRevealed(m_pPlayer->getTeam(), false))
				{
					iPercent += GC.getBARBARIAN_SIEGE_EMPIRE_PERCENT();
				}
			}
		}
	}

	int iLoop;
	for(const CvCity* pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
	{
		if(plotDistance(pLoopCity->getX(), pLoopCity->getY(), kCity.getX(), kCity.getY()) <= GC.getBARBARIAN_SIEGE_THREAT_RANGE())
		{
			iPercent = iPercent * GC.getBARBARIAN_SIEGE_THREAT_PERCENT() / 100;
			break;
		}
	}
	return max(0, iPercent);
}

/// The national reserve is already set. A field decision needs no private assessment of a rival's strength
/// bUnderWay: for an army that has left. Troops at home that are just moving are at home, too. Before it leaves only idle ones count
bool CvMilitaryAI::IsNeededAtHome(bool bUnderWay)
{
	if(!CvCivArmies::IsActive(*m_pPlayer))
		return IsNeededForOperation();
	if(CountFreeLandTroops(bUnderWay) < GetMandatoryReserveSize())
		return true;
	const TeamTypes eTeam = m_pPlayer->getTeam();
	const int iRange = GC.getSP_ARMY_DEFENSE_RANGE();
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		if(pCity->getDamage() * 2 >= pCity->GetMaxHitPoints())
			return true;
		for(int dx = -iRange; dx <= iRange; dx++)
		{
			for(int dy = -iRange; dy <= iRange; dy++)
			{
				const CvPlot* pPlot = plotXYWithRangeCheck(pCity->getX(), pCity->getY(), dx, dy, iRange);
				if(pPlot == NULL || !pPlot->isVisible(eTeam, false))
					continue;
				for(int i = 0; i < pPlot->getNumUnits(); i++)
				{
					const CvUnit* pUnit = pPlot->getUnitByIndex(i);
					if(pUnit != NULL && !pUnit->isInvisible(eTeam, false) && !pUnit->isDelayedDeath() &&
					        pUnit->IsCanAttack() && !pUnit->isEmbarked() && GET_TEAM(eTeam).isAtWar(pUnit->getTeam()))
						return true;
				}
			}
		}
	}
	return false;
}

/// Keep the original home test for an ordinary operation against barbarians
bool CvMilitaryAI::IsNeededForOperation()
{
	const MilitaryAIStrategyTypes eCriticalDefenses = (MilitaryAIStrategyTypes)GC.getInfoTypeForString("MILITARYAISTRATEGY_EMPIRE_DEFENSE_CRITICAL");
	if(eCriticalDefenses != NO_MILITARYAISTRATEGY && IsUsingStrategy(eCriticalDefenses))
	{
		return true;
	}

	bool bAtWar = false;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		const PlayerTypes eLoopPlayer = (PlayerTypes)iPlayerLoop;
		if(eLoopPlayer == m_pPlayer->GetID() || !m_pDiplomacyAI->IsPlayerValid(eLoopPlayer))
		{
			continue;
		}
		const WarStateTypes eWarState = m_pDiplomacyAI->GetWarState(eLoopPlayer);
		if(eWarState == NO_WAR_STATE_TYPE)
		{
			continue;
		}
		bAtWar = true;
		if(eWarState == WAR_STATE_NEARLY_DEFEATED || eWarState == WAR_STATE_DEFENSIVE || eWarState == WAR_STATE_STALEMATE || m_pDiplomacyAI->GetMilitaryThreat(eLoopPlayer) >= THREAT_SEVERE)
		{
			return true;
		}
	}
	if(bAtWar && m_pDiplomacyAI->GetStateAllWars() == STATE_ALL_WARS_LOSING)
	{
		return true;
	}

	// Somebody is about to take one of our cities
	int iLoop;
	for(const CvCity* pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
	{
		if(pLoopCity->getDamage() * 2 >= pLoopCity->GetMaxHitPoints())
		{
			return true;
		}
	}
	return false;
}

/// Call off a siege of barbarians that has lost its point
void CvMilitaryAI::ReviewBarbarianSiege()
{
	CvAIOperation* pSiege = GetBarbarianSiege();
	if(pSiege == NULL)
	{
		return;
	}

	const CvCity* pCity = (pSiege->GetTargetPlot() != NULL) ? pSiege->GetTargetPlot()->getPlotCity() : NULL;
	CvArmyAI* pArmy = (pSiege->GetFirstArmyID() != -1) ? m_pPlayer->getArmyAI(pSiege->GetFirstArmyID()) : NULL;
	if(pCity == NULL || !pCity->isBarbarian())
	{
		CvSiegeLog::End(CvSiegeLog::WHO_OPERATION, m_pPlayer->GetID(), pSiege->GetID(), BARBARIAN_PLAYER, -1, 0, 0, 1);
		pSiege->SetSiegeTurn(-1);	// no second line in the siege log
		pSiege->Kill(AI_ABORT_TARGET_ALREADY_CAPTURED);
	}
	else if(!PlansBarbarianSieges() || ((SP_SMART_WAR_AI_ON && GC.getSP_ARMY_KING_HUNTS() > 0 && CvCivArmies::IsActive(*m_pPlayer)) ? IsNeededAtHome() : IsNeededForOperation()) || (pSiege->GetOperationType() == AI_OPERATION_NAVAL_ATTACK && GC.getBARBARIAN_SIEGE_BY_SEA() <= 0))
	{
		CvSiegeLog::End(CvSiegeLog::WHO_OPERATION, m_pPlayer->GetID(), pSiege->GetID(), BARBARIAN_PLAYER, pCity->GetID(), 0, 0, 2);
		pSiege->SetSiegeTurn(-1);	// no second line in the siege log
		pSiege->Kill(AI_ABORT_WAR_STATE_CHANGE);
	}
	else if(pArmy == NULL || pSiege->GetOperationState() == AI_OPERATION_STATE_RECRUITING_UNITS || (__int64)GetLandPower(*m_pPlayer, *pArmy) * 100 < (__int64)GetBarbarianDefense(*pCity) * GC.getBARBARIAN_SIEGE_RETREAT_PERCENT())
	{
		CvSiegeLog::End(CvSiegeLog::WHO_OPERATION, m_pPlayer->GetID(), pSiege->GetID(), BARBARIAN_PLAYER, pCity->GetID(), 0, 0, 3);
		pSiege->SetSiegeTurn(-1);	// no second line in the siege log
		pSiege->Kill(AI_ABORT_HALF_STRENGTH);
	}
	else if(GC.getGame().getGameTurn() - pSiege->GetSiegeTurn() > GC.getBARBARIAN_SIEGE_MAX_TURNS())
	{
		CvSiegeLog::End(CvSiegeLog::WHO_OPERATION, m_pPlayer->GetID(), pSiege->GetID(), BARBARIAN_PLAYER, pCity->GetID(), 0, 0, 4);
		pSiege->SetSiegeTurn(-1);	// no second line in the siege log
		pSiege->Kill(AI_ABORT_LOST_PATH);	// they are stuck
	}
}

/// Is a field army after the city of a barbarian king? There is one siege at a time, as an army or as an operation
static bool HasKingHunt(const CvCivArmies& kArmies)
{
	const std::vector<CvCivArmy>& vArmies = kArmies.GetAll();
	for(size_t i = 0; i < vArmies.size(); i++)
	{
		if(vArmies[i].eGoal == CvCivArmy::GOAL_KING_CITY && vArmies[i].eEnded == CvCivArmy::END_NONE)
		{
			return true;
		}
	}
	return false;
}

/// Send a field army to a barbarian city, if the troops that we can spare would take it soon, as far as we know. It asks for one estimate, because
/// each costs a search for ways. The army acts in this same turn, and its review calls it off (CvCivArmies::MakePlans)
void CvMilitaryAI::StartKingHunt(const CvMilitaryTarget& kTarget, RaidCheck& kRaid)
{
	if(m_kArmies.CountRunning() >= GC.getSP_ARMY_MAX() || m_kArmies.IsRestingTarget(*kTarget.m_pTargetCity))
	{
		return;
	}
	const CvPlot* pMusterPlot = kTarget.m_pMusterCity->plot();
	std::vector<int> viUnits;
	if(GetBarbarianSiegeFormation(pMusterPlot, NULL, &viUnits) == NO_MUFORMATION || (int)viUnits.size() < GC.getSP_ARMY_MIN_UNITS())
	{
		return;
	}
	bool bChecked;
	const int iTurns = m_kArmies.Estimate(viUnits, *kTarget.m_pTargetCity, NULL, &bChecked);
	if(!bChecked || iTurns <= GC.getSP_ARMY_KING_SIEGE_TURNS())
		kRaid.bBlocked = true;
	if(iTurns > GC.getSP_ARMY_KING_SIEGE_TURNS())
	{
		return;
	}
	m_kArmies.Start(CvCivArmy::GOAL_KING_CITY, CvFieldArmy::STRATEGY_INVADE, *kTarget.m_pTargetCity, viUnits, kTarget.m_pMusterCity->GetID());
}

/// Send spare troops to a barbarian city, if we know one that they can take
void CvMilitaryAI::StartBarbarianSiege(RaidCheck& kRaid)
{
	if(!PlansBarbarianSieges() || m_pPlayer->isMinorCiv() || m_pPlayer->isBarbarian() || GET_PLAYER(BARBARIAN_PLAYER).getNumCities() <= 0 || GetBarbarianSiege() != NULL || HasKingHunt(m_kArmies))
	{
		return;
	}
	const bool bFieldHunt = SP_SMART_WAR_AI_ON && GC.getSP_ARMY_KING_HUNTS() > 0 && CvCivArmies::IsActive(*m_pPlayer);
	if(bFieldHunt ? IsNeededAtHome() : IsNeededForOperation())
	{
		return;
	}

	const CvMilitaryTarget kTarget = bFieldHunt ? FindKnownHunt() : FindBestAttackTarget(AI_OPERATION_BASIC_CITY_ATTACK, BARBARIAN_PLAYER);
	if(kTarget.m_pTargetCity == NULL)
	{
		return;
	}
	// A field army does not cross the sea, so the operation goes there
	if(bFieldHunt && !kTarget.m_bAttackBySea)
	{
		StartKingHunt(kTarget, kRaid);
		return;
	}
	CvAIOperation* pSiege = m_pPlayer->addAIOperation(kTarget.m_bAttackBySea ? AI_OPERATION_NAVAL_ATTACK : AI_OPERATION_BASIC_CITY_ATTACK, BARBARIAN_PLAYER, kTarget.m_pTargetCity->getArea(), kTarget.m_pTargetCity, kTarget.m_pMusterCity);
	if(pSiege == NULL)
	{
		return;
	}
	pSiege->SetSiegeTurn(GC.getGame().getGameTurn());

	// If some troops find no way to the meeting place, those who go are weaker than expected
	CvArmyAI* pArmy = (pSiege->GetFirstArmyID() != -1) ? m_pPlayer->getArmyAI(pSiege->GetFirstArmyID()) : NULL;
	int iTakers = 0;
	for(int iUnitID = (pArmy != NULL) ? pArmy->GetFirstUnitID() : ARMY_NO_UNIT; iUnitID != ARMY_NO_UNIT; iUnitID = pArmy->GetNextUnitID())
	{
		const CvUnit* pUnit = m_pPlayer->getUnit(iUnitID);
		iTakers += (pUnit != NULL && CanTakeCity(*pUnit)) ? 1 : 0;
	}
	if(iTakers < 2 || pSiege->GetOperationState() != AI_OPERATION_STATE_GATHERING_FORCES)
	{
		pSiege->SetSiegeTurn(-1);	// it never set out: no line in the siege log
		pSiege->Kill(AI_ABORT_HALF_STRENGTH);
		return;
	}
	const int iLandPower = GetLandPower(*m_pPlayer, *pArmy);
	if((__int64)iLandPower * 100 < (__int64)GetBarbarianDefense(*kTarget.m_pTargetCity) * GC.getBARBARIAN_SIEGE_STRENGTH_PERCENT())
	{
		pSiege->SetSiegeTurn(-1);	// it never set out: no line in the siege log
		pSiege->Kill(AI_ABORT_HALF_STRENGTH);
		return;
	}
	CvSiegeLog::Begin(CvSiegeLog::WHO_OPERATION, m_pPlayer->GetID(), pSiege->GetID(), *kTarget.m_pTargetCity, 2, 0, iLandPower);
}

/// Do the land attacks of this civilization on cities of others go as field armies?
bool CvMilitaryAI::UsesWarArmies() const
{
	return SP_SMART_WAR_AI_ON && GC.getSP_ARMY_WARS() > 0 && CvCivArmies::IsActive(*m_pPlayer);
}

/// Is this a civilization that we are at war with, and is now the time to attack it? Then eTargetValue says how good a target it is
static bool IsAttackWanted(const CvPlayer& kPlayer, PlayerTypes eEnemy, TargetValueTypes& eTargetValue)
{
	CvDiplomacyAI* pDiplomacyAI = kPlayer.GetDiplomacyAI();
	eTargetValue = NO_TARGET_VALUE;
	if(eEnemy == kPlayer.GetID() || !pDiplomacyAI->IsPlayerValid(eEnemy))
	{
		return false;
	}

	// don't declare any operations if we are not at war, or in a defensive or nearly defeated state
	const WarStateTypes eWarState = pDiplomacyAI->GetWarState(eEnemy);
	if(eWarState == NO_WAR_STATE_TYPE || eWarState == WAR_STATE_DEFENSIVE || eWarState == WAR_STATE_NEARLY_DEFEATED)
	{
		return false;
	}

	const StrengthTypes eMilitaryStrength = pDiplomacyAI->GetPlayerMilitaryStrengthComparedToUs(eEnemy);
	if(eMilitaryStrength <= STRENGTH_AVERAGE || (GC.getAI_MILITARY_IGNORE_BAD_ODDS() == 1))
	{
		eTargetValue = pDiplomacyAI->GetPlayerTargetValue(eEnemy);
		return eTargetValue > TARGET_VALUE_IMPOSSIBLE;
	}
	return false;
}

/// What is a city of an enemy worth to us, if we set out from this city of ours? Its banner tells its size and whether it is a capital, and we
/// remember how the war goes and what became of this place before. Nothing else is asked: neither its yields nor who defends it (ScoreTarget
/// knows both, also in the fog). What only shows on the spot counts while we see it
int CvMilitaryAI::GetArmyTargetWorth(const CvCity& kCity, const CvCity& kHomeCity) const
{
	CvPlot* pPlot = kCity.plot();
	const PlayerTypes eEnemy = kCity.getOwner();
	const bool bOurs = kCity.getOriginalOwner() == m_pPlayer->GetID();
	const bool bCapital = kCity.isCapital() || kCity.IsOriginalCapital();
	const bool bPriority = bOurs || bCapital;
	const bool bWonder = pPlot->isVisible(m_pPlayer->getTeam(), false) && kCity.getNumWorldWonders() > 0;
	const int iDistance = plotDistance(kCity.getX(), kCity.getY(), kHomeCity.getX(), kHomeCity.getY());

	const int iValue = SPWarObjective::Value(kCity.getPopulation(), bCapital, bOurs, bWonder);
	const int iSustain = SPWarLosses::CampaignPercent(GetSPWarPressure(eEnemy), iValue, iDistance, bOurs, bCapital);
	const int iRetention = m_spCampaign.CampaignPercent(pPlot->GetPlotIndex(), GC.getGame().getElapsedGameTurns(), bPriority);
	const int iFunding = SPCampaignProgress::CommitPercent(GetSPFrontStretch(pPlot), GetSPBudgetPressure(eEnemy), bPriority);
	return max(1, (int)((__int64)iValue * iSustain * iRetention * iFunding / 10000));
}

/// Which sea borders this known coast? A fleet can approach only on a revealed edge of the city
static bool KnowsCoast(const CvCity& kCity, TeamTypes eTeam, int iSea = -1)
{
	for(int i = 0; i < NUM_DIRECTION_TYPES; i++)
	{
		const CvPlot* pPlot = plotDirection(kCity.getX(), kCity.getY(), (DirectionTypes)i);
		if(pPlot != NULL && pPlot->isRevealed(eTeam) && pPlot->isShallowWater() && (iSea < 0 || pPlot->getArea() == iSea))
			return true;
	}
	return false;
}

/// Diplomacy decides whether to fight. Assess the objective from our own observations
bool CvMilitaryAI::IsArmyEnemy(PlayerTypes eEnemy) const
{
	return eEnemy >= 0 && eEnemy < MAX_MAJOR_CIVS && eEnemy != m_pPlayer->GetID() && GET_PLAYER(eEnemy).isAlive() &&
	        GET_TEAM(m_pPlayer->getTeam()).isHasMet(GET_PLAYER(eEnemy).getTeam()) &&
	        GET_TEAM(m_pPlayer->getTeam()).isAtWar(GET_PLAYER(eEnemy).getTeam()) &&
	        m_pDiplomacyAI->GetWarGoal(eEnemy) != WAR_GOAL_PEACE;
}

/// Prefer a direct land attack. At sea, gather at a known port within range
void CvMilitaryAI::FindArmyTargets(std::vector<ArmyTarget>& vTargets, bool bRaid) const
{
	const TeamTypes eTeam = m_pPlayer->getTeam();
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		const PlayerTypes eEnemy = (PlayerTypes)iPlayerLoop;
		if(!IsArmyEnemy(eEnemy))
			continue;
		const bool bResting = ShouldSPRegroup(eEnemy);
		if(bRaid && bResting)	// pillage never recovers one of our cities
			continue;
		int iEnemyLoop;
		for(CvCity* pCity = GET_PLAYER(eEnemy).firstCity(&iEnemyLoop); pCity != NULL; pCity = GET_PLAYER(eEnemy).nextCity(&iEnemyLoop))
		{
			if(!pCity->isRevealed(eTeam, false) || m_kArmies.IsRestingTarget(*pCity))
			{
				continue;
			}
			// While the front rests, we only take back what is ours, and only if we see it (FindBestAttackTarget has the same rule)
			if(bResting && (!pCity->plot()->isVisible(eTeam, false) || pCity->getOriginalOwner() != m_pPlayer->GetID()))
			{
				continue;
			}

			const CvCity* pHomeCity = NULL;
			int iHomeDistance = 0;
			int iLoop;
			for(const CvCity* pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
			{
				const int iDistance = plotDistance(pLoopCity->getX(), pLoopCity->getY(), pCity->getX(), pCity->getY());
				const bool bOverseas = pLoopCity->getArea() != pCity->getArea();
				if(iDistance > GC.getSP_ARMY_RANGE() || (bOverseas && (bRaid || GC.getSP_ARMY_SHIPS() < 2 || !KnowsCoast(*pLoopCity, eTeam))))
					continue;
				const bool bDirect = pHomeCity != NULL && pHomeCity->getArea() == pCity->getArea();
				if(bOverseas && bDirect)
					continue;
				if(pHomeCity == NULL || (!bOverseas && !bDirect) || iDistance < iHomeDistance || (iDistance == iHomeDistance && pLoopCity->GetID() < pHomeCity->GetID()))
				{
					pHomeCity = pLoopCity;
					iHomeDistance = iDistance;
				}
			}
			if(pHomeCity == NULL || m_kArmies.FindOfTarget(*pCity) != NULL || m_pPlayer->IsCityAlreadyTargeted(pCity, NO_DOMAIN, 101))
			{
				continue;
			}

			ArmyTarget kTarget = ArmyTarget();
			kTarget.pCity = pCity;
			kTarget.iOwner = eEnemy;
			kTarget.iCityID = pCity->GetID();
			kTarget.iHomeCityID = pHomeCity->GetID();
			kTarget.iDistance = iHomeDistance;
			kTarget.iWorth = bRaid ? 0 : GetArmyTargetWorth(*pCity, *pHomeCity);
			kTarget.iTurns = -1;
			vTargets.push_back(kTarget);
		}
	}
	if(!bRaid)
		std::sort(vTargets.begin(), vTargets.end());
}

/// Operations, field armies and other duties may have taken troops since UpdateBaseData
int CvMilitaryAI::CountFreeLandTroops(bool bOnTheMove) const
{
	int iUnits = 0;
	int iLoop;
	for(CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(!pLoopUnit->IsCanAttack() || pLoopUnit->getDomainType() != DOMAIN_LAND || GetSPLandRole(*pLoopUnit, -1) == SP_OTHER)
		{
			continue;
		}
		if(CvCivArmies::IsFreeToJoin(*pLoopUnit, bOnTheMove) && !pLoopUnit->isCargo() && !pLoopUnit->isEmbarked())
		{
			iUnits++;
		}
	}
	return iUnits;
}

/// Leave the national land reserve free
int CvMilitaryAI::GetNumSpareForArmy() const
{
	return max(0, CountFreeLandTroops() - GetMandatoryReserveSize());
}

/// Is this land unit fit to set out with a field army? The tests of IsFitForBarbarianSiege, with the health that an army asks for
static bool IsFitForArmy(const CvUnit& kUnit)
{
	return kUnit.getDomainType() == DOMAIN_LAND && kUnit.IsCanAttack() && CvCivArmies::IsFreeToJoin(kUnit) && kUnit.canRecruitFromTacticalAI()
	       && kUnit.AI_getUnitAIType() != UNITAI_EXPLORE && kUnit.getDropRange() == 0
	       && kUnit.GetCurrHitPoints() * 100 >= kUnit.GetMaxHitPoints() * GC.getSP_ARMY_RETURN_PERCENT()
	       && kUnit.GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() < GC.getGame().getGameTurn();
}

/// The unit turn (including waking units that waited last turn) follows the military decisions
static bool IsReadyToMarch(const CvUnit& kUnit)
{
	return kUnit.canMove() && !kUnit.TurnProcessed() && !kUnit.IsBusy() && kUnit.GetLengthMissionQueue() == 0 &&
	       !kUnit.isEmbarked() && !kUnit.isCargo();
}

/// A raid gets the last choice, after all city attacks and the home reserve
void CvMilitaryAI::FindRaid()
{
	if(m_kArmies.CountRunning() != 0 || GetBasicAttackOperation(NO_PLAYER) || GetSneakAttackOperation(NO_PLAYER) ||
	        GetShowOfForceOperation(NO_PLAYER) || GetCityStateAttackOperation(NO_PLAYER) || GetPureNavalAttackOperation(NO_PLAYER))
	{
		return;
	}
	const int iNeeded = max(1, GC.getSP_ARMY_RAID_MIN_UNITS());
	if(GetNumSpareForArmy() < iNeeded)
		return;

	const std::vector<int> viGuards = GetCityGuards(true);
	std::vector<int> viRaiders;
	int iLoop;
	for(CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		// The body sends siege weapons to cover the column instead of looking for loot
		if(IsFitForArmy(*pUnit) && IsReadyToMarch(*pUnit) && !pUnit->hasMoved() && GetSPLandRole(*pUnit, -1) != SP_OTHER &&
		        pUnit->baseMoves() >= 2 && pUnit->getUnitInfo().IsPillage() && !FieldArmy::IsSiegeWeapon(*pUnit) &&
		        std::find(viGuards.begin(), viGuards.end(), pUnit->GetID()) == viGuards.end())
		{
			viRaiders.push_back(pUnit->GetID());
		}
	}
	if((int)viRaiders.size() < iNeeded)
		return;
	std::vector<ArmyTarget> vTargets;
	FindArmyTargets(vTargets, true);
	if(!vTargets.empty())
		m_kArmies.ConsiderRaid(vTargets, viRaiders);
}

/// Find recruits near the target for a new army, or near home for a group joining one. Keep substitutes for the group's way check:
/// even when we can spare just one group, one of the nearest units might not be able to reach the meeting place
void CvMilitaryAI::FindArmyRecruits(const CvCity& kCenter, std::vector<int>& viUnits, bool bReinforcing, const CvCity* pLandingTarget)
{
	viUnits.clear();
	const int iRange = bReinforcing ? SP_CITY_GUARD_RADIUS : GC.getSP_ARMY_RANGE();
	const std::vector<int> viGuards = GetCityGuards(true);
	std::vector<std::pair<int, int> > vRecruits;	// distance and ID
	int iLoop;
	for(const CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(!IsFitForArmy(*pLoopUnit) || pLoopUnit->getArea() != kCenter.getArea() || std::find(viGuards.begin(), viGuards.end(), pLoopUnit->GetID()) != viGuards.end())
		{
			continue;
		}
		if(!IsReadyToMarch(*pLoopUnit))
			continue;
		if(pLandingTarget != NULL && (!pLoopUnit->CanEverEmbark() || pLoopUnit->hasMoved() ||
		        FieldArmy::DistanceTo(*pLoopUnit, *pLandingTarget->plot()) > iRange))
			continue;
		const int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), kCenter.getX(), kCenter.getY());
		if(iDistance <= iRange)
		{
			vRecruits.push_back(std::make_pair(iDistance, pLoopUnit->GetID()));
		}
	}
	std::sort(vRecruits.begin(), vRecruits.end());

	if(bReinforcing)
	{
		// Reinforce checks the meeting of the existing army, not the home city.
		for(size_t i = 0; i < vRecruits.size(); i++)
			viUnits.push_back(vRecruits[i].second);
		return;
	}

	const int iMinimum = max(1, GC.getSP_ARMY_MIN_UNITS());
	int iSpare = GetNumSpareForArmy();
	if(pLandingTarget != NULL)
		iSpare = min(iSpare, iMinimum + max(1, GC.getSP_ARMY_REINFORCE_UNITS()));
	if(iSpare < iMinimum || (int)vRecruits.size() < iMinimum)
		return;

	// Check each route before cutting to the reserve. On an expedition this is the way to the port.
	// Keep a taker even in the shortest trial. If none of the nearest troops can occupy, substitute
	// the first reachable taker before the cut, preserving the order of the other troops.
	const FieldArmy::Scope kScope(m_kArmies);
	FieldArmy::ForgetWays(m_kArmies.GetTurn());
	bool bTaker = false;
	for(size_t i = 0; i < vRecruits.size(); i++)
	{
		const CvUnit& kUnit = *m_pPlayer->getUnit(vRecruits[i].second);
		const bool bCanTake = CanTakeCity(kUnit) && !kUnit.isOutOfAttacks();
		// Special movement permissions can give every soldier a separate map. Bound the live batch.
		if(i && i % 16 == 0)
			FieldArmy::ForgetWays(m_kArmies.GetTurn());
		if((int)viUnits.size() >= iSpare && !bCanTake)
			continue;
		if(FieldArmy::GetWay(kUnit, *kCenter.plot())[kUnit.plot()->GetPlotIndex()] < 0)
			continue;
		if(!bTaker && bCanTake && (int)viUnits.size() >= iMinimum)
			viUnits.insert(viUnits.begin() + iMinimum - 1, kUnit.GetID());
		else
			viUnits.push_back(kUnit.GetID());
		bTaker = bTaker || bCanTake;
		if(bTaker && (int)viUnits.size() >= iSpare)
			break;
	}
	FieldArmy::ForgetWays(m_kArmies.GetTurn());
	if(!bTaker)
		viUnits.clear();
	else if((int)viUnits.size() > iSpare)
		viUnits.resize(iSpare);
}

/// Count only the attack places a naval formation has to fill. A siege needs neither its admiral nor its optional ships
static int CoastalSupportLimit(MultiunitFormationTypes eFormation)
{
	const CvMultiUnitFormationInfo* pFormation = GC.getMultiUnitFormationInfo(eFormation);
	int iSlots = 0;
	if(pFormation != NULL)
	{
		for(int i = 0; i < pFormation->getNumFormationSlotEntries(); i++)
		{
			const CvFormationSlotEntry& kSlot = pFormation->getFormationSlotEntry(i);
			if(kSlot.m_requiredSlot && (kSlot.m_primaryUnitType == UNITAI_ATTACK_SEA || kSlot.m_primaryUnitType == UNITAI_ASSAULT_SEA))
				iSlots++;
		}
	}
	return iSlots;
}

/// Ships available for defence or for a siege. Escorts, scouts and transports have other duties
static bool IsReadyWarship(const CvUnit& kUnit)
{
	if(kUnit.getDomainType() != DOMAIN_SEA || !CvCivArmies::IsFreeToJoin(kUnit) || !kUnit.IsCanAttack() ||
	        !kUnit.canRecruitFromTacticalAI() || !IsReadyToMarch(kUnit) || kUnit.hasMoved() || kUnit.hasCargo() ||
	        kUnit.isOutOfAttacks() || kUnit.getNumAttacksMadeThisTurn() > 0 || kUnit.GetCurrHitPoints() <= 0 ||
	        FieldArmy::HealthOf(kUnit) < GC.getSP_ARMY_RETURN_PERCENT() ||
	        kUnit.GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() >= GC.getGame().getGameTurn())
		return false;
	const UnitAITypes eRole = kUnit.AI_getUnitAIType();
	return eRole == UNITAI_ATTACK_SEA || eRole == UNITAI_ASSAULT_SEA || eRole == UNITAI_RESERVE_SEA;
}

/// Who could fill the next slot of a naval siege? Recount after each assignment. The national navy
/// was priced once in UpdateDefenseState. A new or loaded player must wait for that decision.
void CvMilitaryAI::GetNavalRecruits(std::vector<int>& viUnits) const
{
	viUnits.clear();
	if(m_iNavyReserve < 0)
		return;
	const bool bCanSpareLand = GetNumSpareForArmy() > 0;
	const std::vector<int> viGuards = GetCityGuards(true);
	int iHome = 0;
	int iLoop;
	for(CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(IsReadyWarship(*pUnit) && IsAtHome(*pUnit))
			iHome++;
	}
	for(CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(pUnit->getDomainType() == DOMAIN_SEA)
		{
			if(!IsReadyWarship(*pUnit) || pUnit->AI_getUnitAIType() == UNITAI_RESERVE_SEA ||
			        iHome < m_iNavyReserve || (iHome == m_iNavyReserve && IsAtHome(*pUnit)))
				continue;
		}
		else if(!bCanSpareLand || !IsFitForArmy(*pUnit) || !IsReadyToMarch(*pUnit) ||
		        GetSPLandRole(*pUnit, -1) == SP_OTHER || !pUnit->CanEverEmbark())
			continue;
		if(std::find(viGuards.begin(), viGuards.end(), pUnit->GetID()) == viGuards.end())
			viUnits.push_back(pUnit->GetID());
	}
	std::sort(viUnits.begin(), viUnits.end());
}

/// Verify the objective with the selected column. The old operation's score and path tell us nothing about it
static bool HasKnownApproach(CvCivArmies& kArmies, const std::vector<int>& viUnits, const CvCity& kTarget)
{
	const FieldArmy::Scope kScope(kArmies);
	FieldArmy::ForgetWays(kArmies.GetTurn());
	bool bCanTake = false;
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(viUnits[i]);
		if(i && i % 16 == 0)
			FieldArmy::ForgetWays(kArmies.GetTurn());
		if(pUnit == NULL || !IsReadyToMarch(*pUnit) || pUnit->getArea() != kTarget.getArea() ||
		        FieldArmy::GetWay(*pUnit, *kTarget.plot())[pUnit->plot()->GetPlotIndex()] < 0)
		{
			bCanTake = false;
			break;
		}
		if(CanTakeCity(*pUnit) && !pUnit->isOutOfAttacks() && FieldArmy::HealthOf(*pUnit) >= GC.getSP_ARMY_RETREAT_PERCENT())
			bCanTake = true;
	}
	FieldArmy::ForgetWays(kArmies.GetTurn());
	return bCanTake;
}

/// Both coasts and a route between them must be known to a free ship
static bool HasKnownSeaRoute(CvPlayer& kPlayer, const CvCity& kPort, const CvCity& kTarget)
{
	if(!KnowsCoast(kPort, kPlayer.getTeam()) || !KnowsCoast(kTarget, kPlayer.getTeam()))
		return false;
	std::vector<int> viRecruits;
	kPlayer.GetMilitaryAI()->GetNavalRecruits(viRecruits);
	CvCivArmies kArmies;	// an operation can ask outside our turn, even during a paused set of orders
	kArmies.Init(&kPlayer);
	const FieldArmy::Scope kScope(kArmies);
	bool bFound = false;
	int iLoop;
	int iChecked = 0;
	for(const CvUnit* pShip = kPlayer.firstUnit(&iLoop); pShip != NULL; pShip = kPlayer.nextUnit(&iLoop))
	{
		if(pShip->getDomainType() != DOMAIN_SEA || !std::binary_search(viRecruits.begin(), viRecruits.end(), pShip->GetID()) ||
		        !pShip->plot()->isShallowWater() ||
		        !KnowsCoast(kPort, kPlayer.getTeam(), pShip->getArea()) || !KnowsCoast(kTarget, kPlayer.getTeam(), pShip->getArea()))
			continue;
		const std::vector<int>& viWay = FieldArmy::GetWay(*pShip, *kTarget.plot());
		if(viWay[kPort.plot()->GetPlotIndex()] >= 0 && viWay[pShip->plot()->GetPlotIndex()] >= 0)
		{
			bFound = true;
			break;
		}
		if(++iChecked == 16)
			break;
	}
	FieldArmy::ForgetWays(kArmies.GetTurn());
	return bFound;
}

/// The old invasion and fleet operations still sail at lower ship settings. Rank only known coasts.
/// Skip direct land objectives for an invasion. The army has first choice of those.
CvMilitaryTarget CvMilitaryAI::FindKnownNavalTarget(PlayerTypes eEnemy, bool bFleet, int* piScore)
{
	CvMilitaryTarget kTarget;
	if(piScore != NULL)
		*piScore = 0;
	const TeamTypes eTeam = m_pPlayer->getTeam();
	if(!IsArmyEnemy(eEnemy) || IsNeededAtHome() || (!bFleet && !GET_TEAM(eTeam).canEmbark()))
		return kTarget;
	const bool bResting = ShouldSPRegroup(eEnemy);
	std::vector<ArmyTarget> vCandidates;
	int iLoop;
	for(CvCity* pCity = GET_PLAYER(eEnemy).firstCity(&iLoop); pCity != NULL; pCity = GET_PLAYER(eEnemy).nextCity(&iLoop))
	{
		if(!m_kArmies.KnowsCity(*pCity) || !KnowsCoast(*pCity, eTeam) || m_kArmies.FindOfTarget(*pCity) != NULL ||
		        m_kArmies.IsRestingTarget(*pCity) || m_pPlayer->IsCityAlreadyTargeted(pCity, NO_DOMAIN, 101) ||
		        (bResting && (!pCity->plot()->isVisible(eTeam, false) || pCity->getOriginalOwner() != m_pPlayer->GetID())))
			continue;
		int iPortLoop;
		for(const CvCity* pPort = m_pPlayer->firstCity(&iPortLoop); pPort != NULL; pPort = m_pPlayer->nextCity(&iPortLoop))
		{
			if(!KnowsCoast(*pPort, eTeam))
				continue;
			ArmyTarget kPair = ArmyTarget();
			kPair.pCity = pCity;
			kPair.iOwner = eEnemy;
			kPair.iCityID = pCity->GetID();
			kPair.iHomeCityID = pPort->GetID();
			kPair.iDistance = plotDistance(pCity->getX(), pCity->getY(), pPort->getX(), pPort->getY());
			kPair.iWorth = GetArmyTargetWorth(*pCity, *pPort);
			vCandidates.push_back(kPair);
		}
	}
	// Keep the original search limit. Equal pairs retain their port order.
	std::stable_sort(vCandidates.begin(), vCandidates.end());
	for(size_t i = 0; i < vCandidates.size() && i < 25; i++)
	{
		const ArmyTarget& kPair = vCandidates[i];
		CvCity* pPort = m_pPlayer->getCity(kPair.iHomeCityID);
		if(!bFleet && pPort->getArea() == kPair.pCity->getArea())
		{
			// A known direct march at most twice as long takes precedence over shipping soldiers.
			CvCivArmies kRoutes;
			kRoutes.Init(m_pPlayer);
			const FieldArmy::Scope kScope(kRoutes);
			int iUnitLoop;
			bool bDirect = false;
			for(const CvUnit* pUnit = m_pPlayer->firstUnit(&iUnitLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iUnitLoop))
			{
				if(!IsFitForArmy(*pUnit) || !IsReadyToMarch(*pUnit) || pUnit->getArea() != pPort->getArea())
					continue;
				const int iCost = FieldArmy::GetWay(*pUnit, *kPair.pCity->plot())[pPort->plot()->GetPlotIndex()];
				bDirect = iCost >= 0 && iCost <= 2 * FieldArmy::COST_FLAT * kPair.iDistance;
				break;
			}
			FieldArmy::ForgetWays(kRoutes.GetTurn());
			if(bDirect)
				continue;
		}
		if(!HasKnownSeaRoute(*m_pPlayer, *pPort, *kPair.pCity))
			continue;
		kTarget.m_pMusterCity = pPort;
		kTarget.m_pTargetCity = kPair.pCity;
		kTarget.m_bAttackBySea = true;
		kTarget.m_iPathLength = kPair.iDistance;
		if(piScore != NULL)
			*piScore = kPair.iWorth;
		break;
	}
	return kTarget;
}

/// Civilizations hunting a king keep the strength test and known value of his cities. Never use the omniscient step finder
CvMilitaryTarget CvMilitaryAI::FindKnownHunt()
{
	CvMilitaryTarget kBest;
	__int64 iBest = 0;
	int iRequired = 0;
	bool bSea = GC.getBARBARIAN_SIEGE_BY_SEA() > 0 && GET_TEAM(m_pPlayer->getTeam()).canEmbark();
	if(bSea)
	{
		const int iFilled = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_NAVAL_INVASION, true, &iRequired);
		bSea = iFilled >= iRequired;
	}
	int iHomeLoop;
	for(CvCity* pHome = m_pPlayer->firstCity(&iHomeLoop); pHome != NULL; pHome = m_pPlayer->nextCity(&iHomeLoop))
	{
		int iLandPower = 0;
		std::vector<int> viUnits;
		const bool bLand = GetBarbarianSiegeFormation(pHome->plot(), &iLandPower, &viUnits) != NO_MUFORMATION &&
		        (int)viUnits.size() >= GC.getSP_ARMY_MIN_UNITS();
		int iSeaPower = 0;
		std::vector<int> viMarines;
		const bool bPort = bSea && KnowsCoast(*pHome, m_pPlayer->getTeam()) &&
		        FindBarbarianSiegeForce(MUFORMATION_NAVAL_INVASION, pHome->plot(), iSeaPower, &viMarines);
		if(!bLand && !bPort)
			continue;

		int iCityLoop;
		for(CvCity* pCity = GET_PLAYER(BARBARIAN_PLAYER).firstCity(&iCityLoop); pCity != NULL; pCity = GET_PLAYER(BARBARIAN_PLAYER).nextCity(&iCityLoop))
		{
			if(!m_kArmies.KnowsCity(*pCity) || m_kArmies.FindOfTarget(*pCity) != NULL || m_kArmies.IsRestingTarget(*pCity))
				continue;
			const int iDistance = plotDistance(pCity->getX(), pCity->getY(), pHome->getX(), pHome->getY());
			if(iDistance > GC.getBARBARIAN_SIEGE_RANGE())
				continue;
			const int iDefense = max(1, GetBarbarianDefense(*pCity));
			const __int64 iNeeded = (__int64)iDefense * GC.getBARBARIAN_SIEGE_STRENGTH_PERCENT();
			const bool bDirect = bLand && (__int64)iLandPower * 100 >= iNeeded && HasKnownApproach(m_kArmies, viUnits, *pCity);
			if(!bDirect && (!bPort || (__int64)iSeaPower * 100 < iNeeded || !HasKnownSeaRoute(*m_pPlayer, *pHome, *pCity)))
				continue;
			const int iPower = bDirect ? iLandPower : iSeaPower;
			const __int64 iRatio = min((__int64)iPower * 100 / iDefense, (__int64)2 * GC.getBARBARIAN_SIEGE_STRENGTH_PERCENT());
			const __int64 iScore = iRatio * GetBarbarianCityValue(*pCity) * (1 + pCity->getPopulation() / 3) / (1 + iDistance);
			if(iScore > iBest)
			{
				iBest = iScore;
				kBest.m_pTargetCity = pCity;
				kBest.m_pMusterCity = pHome;
				kBest.m_bAttackBySea = !bDirect;
				kBest.m_iPathLength = iDistance;
				kBest.iMusterNearbyUnitPower = iPower;
				kBest.iTargetNearbyUnitPower = iDefense;
			}
		}
	}
	return kBest;
}

/// One known, usable place beside the city per ship. A strait may be closed to this ship even if its neighbours can pass
static bool ClaimCoastalPlace(const CvUnit& kShip, const CvCity& kCity, std::vector<const CvPlot*>& vpPlaces)
{
	const int iHere = kShip.plot()->GetPlotIndex();
	const int iCost = FieldArmy::GetWay(kShip, *kCity.plot())[iHere];
	// Charge detours and danger against the same range as a straight sail
	const int iLimit = FieldArmy::COST_FLAT * GC.getSP_ARMY_RANGE();
	if(iCost < 0 || iCost > iLimit)
		return false;
	for(size_t i = 0; i < vpPlaces.size(); i++)
	{
		const CvPlot& kPlace = *vpPlaces[i];
		if(!kPlace.isShallowWater() || kPlace.getArea() != kShip.getArea() || !FieldArmy::Owner().CanPass(kShip, kPlace) ||
		        !FieldArmy::HasRoom(kPlace, kShip))
			continue;
		// The route checks the remembered terrain of its endpoint as well as every intermediate plot.
		const int iWay = FieldArmy::GetWay(kShip, kPlace)[iHere];
		if(iWay >= 0 && iWay < iLimit)
		{
			vpPlaces.erase(vpPlaces.begin() + i);
			return true;
		}
	}
	return false;
}

/// Leave free guards at home, where they count once toward the reserve. Even a torpedo boat can escort a crossing
static int FindReadyShips(CvPlayer& kPlayer, const CvCity& kCity, bool bEscort, std::vector<std::pair<int, int> >& vNear)
{
	CvMilitaryAI& kMilitary = *kPlayer.GetMilitaryAI();
	const std::vector<int> viGuards = kMilitary.GetCityGuards(true);
	int iAtHome = 0;
	int iLoop;
	for(const CvUnit* pShip = kPlayer.firstUnit(&iLoop); pShip != NULL; pShip = kPlayer.nextUnit(&iLoop))
	{
		if(!IsReadyWarship(*pShip))
			continue;
		if(kMilitary.IsAtHome(*pShip))
			iAtHome++;
		if(pShip->AI_getUnitAIType() == UNITAI_RESERVE_SEA || !pShip->plot()->isWater() ||
		        (!bEscort && pShip->getUnitInfo().IsRangeAttackOnlyInDomain()) ||
		        std::find(viGuards.begin(), viGuards.end(), pShip->GetID()) != viGuards.end())
			continue;
		const int iDistance = FieldArmy::DistanceTo(*pShip, *kCity.plot());
		if(iDistance <= GC.getSP_ARMY_RANGE())
			vNear.push_back(std::make_pair(iDistance, pShip->GetID()));
	}
	std::sort(vNear.begin(), vNear.end());
	return iAtHome;
}

/// Keep the recommended navy at home. A free guard counts once toward it but never sails. Ships follow the required land troops,
/// so every prefix the size search tries still has them. Estimate checks the shared meeting place for each such prefix
static void AddCoastalSupport(CvPlayer& kPlayer, CvCivArmies::Target& kTarget, int iNavySize, int iMinLand)
{
	CvMilitaryAI& kMilitary = *kPlayer.GetMilitaryAI();
	CvCivArmies& kArmies = *kMilitary.GetArmies();
	const CvCity& kCity = *kTarget.pCity;
	std::vector<const CvPlot*> vpPlaces;
	for(int i = 0; i < NUM_DIRECTION_TYPES; i++)
	{
		const CvPlot* pPlot = plotDirection(kCity.getX(), kCity.getY(), (DirectionTypes)i);
		if(pPlot != NULL && kArmies.KnowsPlot(*pPlot) && pPlot->isShallowWater() &&
		        (!pPlot->isVisible(kPlayer.getTeam()) || !pPlot->isVisibleEnemyUnit(kPlayer.GetID())))
			vpPlaces.push_back(pPlot);
	}
	if(vpPlaces.empty())
		return;

	const int iLimit = CoastalSupportLimit(MUFORMATION_NAVAL_SQUADRON);
	if(iLimit <= 0)
		return;
	std::vector<std::pair<int, int> > vNear;
	int iAtHome = FindReadyShips(kPlayer, kCity, false, vNear);
	if(iAtHome < iNavySize || vNear.empty())
		return;
	const FieldArmy::Scope kScope(kArmies);
	FieldArmy::ForgetWays(kArmies.GetTurn());
	int iShips = 0;
	int iSea = -1;
	for(size_t i = 0; i < vNear.size() && iShips < iLimit && !vpPlaces.empty(); i++)
	{
		const CvUnit* pShip = FieldArmy::FindUnit(vNear[i].second);
		if(pShip == NULL || (iShips > 0 && pShip->getArea() != iSea))
			continue;
		const bool bHome = kMilitary.IsAtHome(*pShip);
		if((bHome && iAtHome <= iNavySize) || !ClaimCoastalPlace(*pShip, kCity, vpPlaces))
			continue;
		iSea = pShip->getArea();
		kTarget.viUnits.insert(kTarget.viUnits.begin() + iMinLand + iShips, pShip->GetID());
		iShips++;
		if(bHome)
			iAtHome--;
	}
	FieldArmy::ForgetWays(kArmies.GetTurn());
}

/// The escorts sail from the embarkation coast. Only a fleet needs to reach the city itself.
/// Keep the home navy as in a coastal siege and search no more than one squadron's worth of alternatives per required place
static void FindExpeditionShips(CvPlayer& kPlayer, const CvCity& kCoast, int iNavySize, bool bFleet, std::vector<int>& viShips)
{
	if(!KnowsCoast(kCoast, kPlayer.getTeam()))
		return;
	const int iLimit = CoastalSupportLimit(bFleet ? MUFORMATION_PURE_NAVAL_CITY_ATTACK : MUFORMATION_NAVAL_SQUADRON);
	if(iLimit <= 0)
		return;
	CvMilitaryAI& kMilitary = *kPlayer.GetMilitaryAI();
	std::vector<std::pair<int, int> > vNear;
	int iAtHome = FindReadyShips(kPlayer, kCoast, !bFleet, vNear);
	if(iAtHome < iNavySize || vNear.empty())
		return;
	CvCivArmies& kArmies = *kMilitary.GetArmies();
	const FieldArmy::Scope kScope(kArmies);
	FieldArmy::ForgetWays(kArmies.GetTurn());
	int iSea = -1;
	int iSearches = 0;
	// The first hull of a fleet must be able to occupy the city. Every shorter offer keeps it
	for(int iPass = bFleet ? 0 : 1; iPass < 2; iPass++)
	{
		for(size_t i = 0; i < vNear.size() && (int)viShips.size() < iLimit && iSearches < iLimit * iLimit; i++)
		{
			const CvUnit* pShip = FieldArmy::FindUnit(vNear[i].second);
			if(pShip == NULL || !pShip->plot()->isShallowWater() || (iSea >= 0 && pShip->getArea() != iSea) ||
			        (iSea < 0 && !KnowsCoast(kCoast, kPlayer.getTeam(), pShip->getArea())) ||
			        (!viShips.empty() && pShip->GetID() == viShips.front()))
				continue;
			if(iPass == 0 && (!pShip->IsCanAttackWithMove() || pShip->isNoCapture()))
				continue;
			const bool bHome = kMilitary.IsAtHome(*pShip);
			if(bHome && iAtHome <= iNavySize)
				continue;
			iSearches++;
			const int iWay = FieldArmy::GetWay(*pShip, *kCoast.plot())[pShip->plot()->GetPlotIndex()];
			if(iWay < 0 || iWay > FieldArmy::COST_FLAT * GC.getSP_ARMY_RANGE())
				continue;
			iSea = pShip->getArea();
			viShips.push_back(pShip->GetID());
			if(bHome)
				iAtHome--;
			if(iPass == 0)
				break;
		}
		if(viShips.empty())
			break;
	}
	FieldArmy::ForgetWays(kArmies.GetTurn());
}

/// Would an army with this estimate take its city in time?
static bool IsSoonEnough(int iTurns)
{
	return iTurns <= GC.getSP_ARMY_SIEGE_TURNS() && iTurns < FieldArmy::NEVER;
}

/// SPArmyChoice.csv, numbers only but for the H:
///	turn,player,units to spare,3 x (owner,city,worth,units,estimate,product),owner,city,size,estimates asked,army
///	turn,player,H,owner,city,units,estimate,army			a sneak attack that goes on as an army
/// A target that is missing has the city -1, an estimate that nobody asked for is -1, and army 0 = none started
static void LogArmyChoice(const CvPlayer& kPlayer, const char* szKind, const std::vector<int>& viNumbers)
{
	FILogFile* pLog = LOGFILEMGR.GetLog("SPArmyChoice.csv", FILogFile::kDontTimeStamp);
	if(pLog == NULL)
	{
		return;
	}
	CvString strLine;
	strLine.Format("%d,%d%s", GC.getGame().getGameTurn(), (int)kPlayer.GetID(), szKind);
	for(size_t i = 0; i < viNumbers.size(); i++)
	{
		CvString strNumber;
		strNumber.Format(",%d", viNumbers[i]);
		strLine += strNumber;
	}
	pLog->Msg("%s", strLine.c_str());
}

/// A land base may have no direct way to the target. Keep the closest known departure port as an alternative
static const CvCity* FindInvasionPort(const CvPlayer& kPlayer, const CvCity& kTarget)
{
	const CvCity* pBest = NULL;
	int iBest = GC.getSP_ARMY_RANGE();
	int iLoop;
	for(const CvCity* pPort = kPlayer.firstCity(&iLoop); pPort != NULL; pPort = kPlayer.nextCity(&iLoop))
	{
		const int iDistance = plotDistance(pPort->getX(), pPort->getY(), kTarget.getX(), kTarget.getY());
		if(iDistance > iBest || (iDistance == iBest && pBest != NULL && pPort->GetID() >= pBest->GetID()) ||
		        pPort->getArea() == kTarget.getArea() || !KnowsCoast(*pPort, kPlayer.getTeam()))
			continue;
		pBest = pPort;
		iBest = iDistance;
	}
	return pBest;
}

/// Only replace a previous offer when the port can supply both a column and its escorts
int CvMilitaryAI::OfferLanding(ArmyTarget& kTarget, const CvCity& kPort, int iNavySize)
{
	const int iMinUnits = max(1, GC.getSP_ARMY_MIN_UNITS());
	std::vector<int> viLand;
	FindArmyRecruits(kPort, viLand, false, kTarget.pCity);
	if((int)viLand.size() < iMinUnits)
		return 0;
	std::vector<int> viEscorts;
	FindExpeditionShips(*m_pPlayer, kPort, iNavySize, false, viEscorts);
	if((int)viEscorts.size() < CvCivArmy::EscortsNeeded(iMinUnits))
		return 0;
	if((int)viEscorts.size() < CvCivArmy::EscortsNeeded((int)viLand.size()))
		viLand.resize(iMinUnits);
	viLand.insert(viLand.begin() + iMinUnits, viEscorts.begin(), viEscorts.end());
	kTarget.viUnits.swap(viLand);
	kTarget.iHomeCityID = kPort.GetID();
	kTarget.iWorth = GetArmyTargetWorth(*kTarget.pCity, kPort);
	return iMinUnits + (int)viEscorts.size();
}

/// Send a field army against a city of an enemy civilization, if we know one that the troops we can spare would take soon. True = one set out.
/// Of the three cities that are worth most, the one with the best product of worth and speed is taken, and no more units go than are needed.
/// Up to three cities. Try the alternatives in order and shorten only the winner, on the same estimate budget
bool CvMilitaryAI::StartWarArmy(RaidCheck& kRaid, int iNavySize)
{
	const int iMinUnits = max(1, GC.getSP_ARMY_MIN_UNITS());
	const int iSpare = GetNumSpareForArmy();
	if(m_kArmies.CountRunning() >= GC.getSP_ARMY_MAX())
		return false;
	const bool bNaval = UsesWarArmies() && GC.getSP_ARMY_SHIPS() >= 2;
	if(iSpare < iMinUnits && !bNaval)
	{
		kRaid.bLandChecked = true;
		return false;
	}

	const size_t uiCities = 3;
	std::vector<ArmyTarget> vTargets;
	FindArmyTargets(vTargets);
	if(vTargets.size() > uiCities)
	{
		vTargets.erase(vTargets.begin() + uiCities, vTargets.end());
	}

	int iEstimates = 0;
	int iBest = -1;
	int iBestMinimum = iMinUnits;
	for(size_t i = 0; i < vTargets.size(); i++)
	{
		ArmyTarget& kTarget = vTargets[i];
		const CvCity* pHome = m_pPlayer->getCity(kTarget.iHomeCityID);
		if(pHome == NULL)
		{
			kRaid.bBlocked = true;
			continue;
		}
		const bool bLanding = bNaval && pHome->getArea() != kTarget.pCity->getArea();
		int iMinimum = iMinUnits;
		int iLand = 0;
		if(iSpare >= iMinUnits)
		{
			if(bLanding)
				iMinimum = OfferLanding(kTarget, *pHome, iNavySize);
			else
			{
				FindArmyRecruits(*kTarget.pCity, kTarget.viUnits);
				iLand = (int)kTarget.viUnits.size();
				if(iLand >= iMinUnits && GC.getSP_ARMY_SHIPS() > 0)
					AddCoastalSupport(*m_pPlayer, kTarget, iNavySize, iMinUnits);
			}
		}

		bool bChecked = true;
		if(iMinimum > 0 && (int)kTarget.viUnits.size() >= iMinimum)
		{
			kTarget.iTurns = m_kArmies.Estimate(kTarget.viUnits, *kTarget.pCity, NULL, &bChecked);
			iEstimates++;
			const int iShips = (int)kTarget.viUnits.size() - iLand;
			if(!bLanding && iShips > 0 && bChecked && !IsSoonEnough(kTarget.iTurns))
			{
				// A direct siege can go on without its ships
				kTarget.viUnits.erase(kTarget.viUnits.begin() + iMinUnits, kTarget.viUnits.begin() + iMinUnits + iShips);
				kTarget.iTurns = m_kArmies.Estimate(kTarget.viUnits, *kTarget.pCity, NULL, &bChecked);
				iEstimates++;
			}
		}
		// A blocked land column says nothing about a fleet, even when every land slot was filled
		if(bNaval && bChecked && (kTarget.iTurns < 0 || !IsSoonEnough(kTarget.iTurns)) &&
		        KnowsCoast(*kTarget.pCity, m_pPlayer->getTeam()))
		{
			std::vector<int> viFleet;
			FindExpeditionShips(*m_pPlayer, *kTarget.pCity, iNavySize, true, viFleet);
			if(!viFleet.empty())
			{
				kTarget.viUnits.swap(viFleet);
				// A lone melee hull may look fast on paper but lose the fight after the first counterattack
				iMinimum = min(iMinUnits, (int)kTarget.viUnits.size());
				kTarget.iTurns = m_kArmies.Estimate(kTarget.viUnits, *kTarget.pCity, NULL, &bChecked);
				iEstimates++;
			}
		}
		if(bNaval && !bLanding && bChecked && iSpare >= iMinUnits && (kTarget.iTurns < 0 || !IsSoonEnough(kTarget.iTurns)))
		{
			const CvCity* pPort = FindInvasionPort(*m_pPlayer, *kTarget.pCity);
			if(pPort != NULL)
			{
				iMinimum = OfferLanding(kTarget, *pPort, iNavySize);
				if(iMinimum > 0)
				{
					kTarget.iTurns = m_kArmies.Estimate(kTarget.viUnits, *kTarget.pCity, NULL, &bChecked);
					iEstimates++;
				}
			}
		}
		if(!bChecked)
		{
			kRaid.bBlocked = true;	// a refused estimate cannot rule out an attack
			break;
		}
		if(kTarget.iTurns < 0 || !IsSoonEnough(kTarget.iTurns))
			continue;
		kRaid.bBlocked = true;	// even if Start later refuses the troops
		kTarget.iValue = kTarget.iWorth * (GC.getSP_ARMY_SIEGE_TURNS() + 1 - kTarget.iTurns);
		if(kTarget.iValue > 0 && (iBest < 0 || kTarget.iValue > vTargets[iBest].iValue))
		{
			iBest = (int)i;
			iBestMinimum = iMinimum;
		}
	}

	kRaid.bLandChecked = true;
	int iArmyID = 0;
	int iSize = 0;
	if(iBest >= 0)
	{
		// All of them are enough. Would the nearest ones do, so that the others stay for the next army and for our own cities?
		const ArmyTarget& kTarget = vTargets[iBest];
		std::vector<int> viUnits = kTarget.viUnits;
		int iTooFew = iBestMinimum - 1;
		for(int iTry = 0; iTry < 4 && iTooFew + 1 < (int)viUnits.size(); iTry++)
		{
			const int iTrySize = (iTry == 0) ? iBestMinimum : (iTooFew + (int)viUnits.size()) / 2;
			const std::vector<int> viTry(viUnits.begin(), viUnits.begin() + iTrySize);
			bool bChecked;
			const int iTurns = m_kArmies.Estimate(viTry, *kTarget.pCity, NULL, &bChecked);
			iEstimates++;
			if(!bChecked)
				break;
			if(IsSoonEnough(iTurns))
			{
				viUnits = viTry;
			}
			else
			{
				iTooFew = iTrySize;
			}
		}
		iSize = (int)viUnits.size();
		iArmyID = m_kArmies.Start(CvCivArmy::GOAL_CITY, CvFieldArmy::STRATEGY_INVADE, *kTarget.pCity, viUnits, kTarget.iHomeCityID);
	}

	if(GC.getLogging() && GC.getAILogging())
	{
		std::vector<int> viNumbers(1, iSpare);
		for(size_t i = 0; i < uiCities; i++)
		{
			const bool bThere = i < vTargets.size();
			viNumbers.push_back(bThere ? vTargets[i].iOwner : -1);
			viNumbers.push_back(bThere ? vTargets[i].iCityID : -1);
			viNumbers.push_back(bThere ? vTargets[i].iWorth : 0);
			viNumbers.push_back(bThere ? (int)vTargets[i].viUnits.size() : 0);
			viNumbers.push_back(bThere ? vTargets[i].iTurns : -1);
			viNumbers.push_back(bThere ? vTargets[i].iValue : 0);
		}
		viNumbers.push_back(iBest >= 0 ? vTargets[iBest].iOwner : -1);
		viNumbers.push_back(iBest >= 0 ? vTargets[iBest].iCityID : -1);
		viNumbers.push_back(iSize);
		viNumbers.push_back(iEstimates);
		viNumbers.push_back(iArmyID);
		LogArmyChoice(*m_pPlayer, "", viNumbers);
	}
	return iArmyID != 0;
}

/// Could this unit join a field army if it were in no army of an operation? The other tests of CvCivArmies::IsFreeToJoin, on land
static bool IsBoundByOperationOnly(const CvUnit& kUnit)
{
	return !kUnit.isDelayedDeath() && kUnit.plot() != NULL && kUnit.getDomainType() == DOMAIN_LAND && kUnit.IsCombatUnit() && !kUnit.IsImmobile()
	       && !CvCivArmies::IsCommanded(kUnit) && kUnit.GetProvinceTask() == PROVINCE_TASK_NONE && kUnit.GetProvinceLevy() < 0
	       && !kUnit.isCargo() && !kUnit.hasCargo() && !kUnit.IsBusy() && kUnit.GetLengthMissionQueue() == 0;
}

/// There is war now, and a sneak attack by land is still on its way: its troops go on as a field army if they would take their city soon. Else
/// the operation goes on. Leave its roster intact until the new commander has accepted the troops
bool CvMilitaryAI::HandOverSneakAttack(RaidCheck& kRaid)
{
	if(m_kArmies.CountRunning() >= GC.getSP_ARMY_MAX())
	{
		return false;
	}
	const TeamTypes eTeam = m_pPlayer->getTeam();
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		const PlayerTypes eEnemy = (PlayerTypes)iPlayerLoop;
		int iOperationID;
		if(!IsArmyEnemy(eEnemy) || !m_pPlayer->haveAIOperationOfType(AI_OPERATION_SNEAK_CITY_ATTACK, &iOperationID, eEnemy))
		{
			continue;
		}

		CvAIOperation* pOperation = m_pPlayer->getAIOperation(iOperationID);
		CvPlot* pGoal = pOperation->GetTargetPlot();
		CvCity* pCity = pGoal != NULL && m_kArmies.KnowsPlot(*pGoal) ? pGoal->getPlotCity() : NULL;
		if(pCity == NULL || !pCity->isRevealed(eTeam, false) || pCity->getOwner() != eEnemy || m_kArmies.FindOfTarget(*pCity) != NULL ||
		        m_pPlayer->IsCityAlreadyTargeted(pCity, NO_DOMAIN, 101, iOperationID) || m_kArmies.IsRestingTarget(*pCity) || (ShouldSPRegroup(eEnemy) &&
		        (!pGoal->isVisible(eTeam, false) || pCity->getOriginalOwner() != m_pPlayer->GetID())))
		{
			return false;
		}
		std::vector<int> viUnits;
		CvArmyAI* pArmy = (pOperation->GetFirstArmyID() != -1) ? m_pPlayer->getArmyAI(pOperation->GetFirstArmyID()) : NULL;
		for(int iUnitID = (pArmy != NULL) ? pArmy->GetFirstUnitID() : ARMY_NO_UNIT; iUnitID != ARMY_NO_UNIT; iUnitID = pArmy->GetNextUnitID())
		{
			const CvUnit* pUnit = m_pPlayer->getUnit(iUnitID);
			if(pUnit != NULL && pUnit->getArmyID() == pOperation->GetFirstArmyID() && IsBoundByOperationOnly(*pUnit))
			{
				viUnits.push_back(iUnitID);
			}
		}
		if((int)viUnits.size() < max(1, GC.getSP_ARMY_MIN_UNITS()) || !HasKnownApproach(m_kArmies, viUnits, *pCity))
		{
			return false;
		}

		int iArmyID = 0;
		bool bChecked;
		const int iTurns = m_kArmies.Estimate(viUnits, *pCity, NULL, &bChecked);
		if(!bChecked || IsSoonEnough(iTurns))
			kRaid.bBlocked = true;
		if(IsSoonEnough(iTurns))
		{
			const CvCity* pStartCity = (pOperation->GetStartCityPlot() != NULL) ? pOperation->GetStartCityPlot()->getPlotCity() : NULL;
			const int iStartCityID = (pStartCity != NULL && pStartCity->getOwner() == m_pPlayer->GetID()) ? pStartCity->GetID() : -1;
			// Start checks IsFreeToJoin again. Temporarily clear only the back references, without changing a
			// formation slot or issuing an order. On refusal even a pending mission stays with its old operation.
			const int iOldArmyID = pOperation->GetFirstArmyID();
			for(size_t i = 0; i < viUnits.size(); i++)
				m_pPlayer->getUnit(viUnits[i])->setArmyID(FFreeList::INVALID_INDEX);
			iArmyID = m_kArmies.Start(CvCivArmy::GOAL_CITY, CvFieldArmy::STRATEGY_INVADE, *pCity, viUnits, iStartCityID);
			if(iArmyID != 0)
				pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
			else
			{
				for(size_t i = 0; i < viUnits.size(); i++)
					m_pPlayer->getUnit(viUnits[i])->setArmyID(iOldArmyID);
			}
		}
		if(GC.getLogging() && GC.getAILogging())
		{
			std::vector<int> viNumbers(1, (int)eEnemy);
			viNumbers.push_back(pCity->GetID());
			viNumbers.push_back((int)viUnits.size());
			viNumbers.push_back(iTurns);
			viNumbers.push_back(iArmyID);
			LogArmyChoice(*m_pPlayer, ",H", viNumbers);
		}
		return iArmyID != 0;
	}
	return false;
}

/// Can a group join this siege before the army makes its own review? Count only its living troops, without the proposed recruits
bool CvMilitaryAI::CanReinforceSiege(const CvCivArmy& kArmy) const
{
	const CvFieldArmy& kPlan = kArmy.kPlan;
	const PlayerTypes eEnemy = kPlan.eEnemy;
	const int iTurn = GC.getGame().getGameTurn();
	const int iLimit = max(1, GC.getSP_ARMY_STALL_TURNS());
	if(kArmy.eEnded != CvCivArmy::END_NONE || kPlan.eStrategy != CvFieldArmy::STRATEGY_INVADE ||
	        (kArmy.eGoal != CvCivArmy::GOAL_CITY && kArmy.eGoal != CvCivArmy::GOAL_KING_CITY) ||
	        kArmy.iHoldTurns >= iLimit || iTurn - kArmy.iStartTurn > GC.getSP_ARMY_MAX_TURNS())
	{
		return false;
	}

	if(eEnemy == BARBARIAN_PLAYER)
	{
		if(!PlansBarbarianSieges())
		{
			return false;
		}
	}
	else if(eEnemy < 0 || eEnemy >= MAX_MAJOR_CIVS || m_pDiplomacyAI->GetWarGoal(eEnemy) == WAR_GOAL_PEACE)
	{
		return false;
	}
	const CvPlayer& kEnemy = GET_PLAYER(eEnemy);
	if(!kEnemy.isAlive() || !GET_TEAM(m_pPlayer->getTeam()).isAtWar(kEnemy.getTeam()) || ShouldSPRegroup(eEnemy))
	{
		return false;
	}
	const CvCity* pTarget = kEnemy.getCity(kPlan.iCityID);
	if(pTarget == NULL || pTarget->getOwner() != eEnemy || pTarget->plot()->GetPlotIndex() != kArmy.iTargetPlot ||
	        !pTarget->isRevealed(m_pPlayer->getTeam(), false) || m_kArmies.IsRestingTarget(*pTarget))
	{
		return false;
	}
	// At the stall limit wait for the army's review to confirm a new gain. Shooting off the same healing is not progress
	if(kPlan.ePhase == CvFieldArmy::PHASE_ATTACK && iTurn - kArmy.iLastGainTurn >= iLimit)
	{
		return false;
	}

	int iLiving = 0;
	__int64 iStrength = 0;
	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		const CvUnit* pUnit = m_pPlayer->getUnit(kPlan.viUnits[i]);
		if(pUnit != NULL && !pUnit->isDelayedDeath() && pUnit->plot() != NULL)
		{
			iLiving++;
			iStrength += FieldArmy::StrengthOf(*pUnit);
		}
	}
	// Only a whole group can join. Adding it to more than the original number would exceed the limit
	return iLiving > 0 && iLiving <= kArmy.iStartUnits && iStrength * 100 >= (__int64)kArmy.iStartStrength * GC.getSP_ARMY_LOSS_PERCENT();
}

/// Serve the oldest siege first. Each group that joins changes the reserve and the list of free units for the next siege
void CvMilitaryAI::ReinforceSieges()
{
	const int iGroup = max(1, GC.getSP_ARMY_REINFORCE_UNITS());
	std::vector<int> viArmies;
	m_kArmies.GetArmies(viArmies);
	for(size_t i = 0; i < viArmies.size(); i++)
	{
		const int iArmyID = viArmies[i];
		const CvCivArmy* pArmy = m_kArmies.Find(iArmyID);
		if(pArmy == NULL || pArmy->iHomeCityID < 0 || !CanReinforceSiege(*pArmy))
		{
			continue;
		}
		// A fleet cannot take land replacements. A later wave must never embark on its own
		if(pArmy->eGoal == CvCivArmy::GOAL_CITY && pArmy->kPlan.iLandMeeting < 0 && pArmy->kPlan.iSeaMeeting >= 0)
			continue;
		const CvCity* pHome = m_pPlayer->getCity(pArmy->iHomeCityID);
		if(pHome == NULL)
		{
			continue;
		}
		if(GetNumSpareForArmy() < iGroup)
		{
			break;
		}
		std::vector<int> viUnits;
		FindArmyRecruits(*pHome, viUnits, true);
		if((int)viUnits.size() < iGroup)
		{
			continue;
		}
		if(iGroup > 1)
		{
			m_kArmies.Reinforce(iArmyID, viUnits, iGroup);
		}
		else
		{
			// A minimum of one takes every reachable unit offered. Try each local candidate at most once
			for(size_t j = 0; j < viUnits.size(); j++)
			{
				if(m_kArmies.Reinforce(iArmyID, std::vector<int>(1, viUnits[j]), 1) > 0)
				{
					break;
				}
			}
		}
	}
}

/// Abort or start operations as appropriate given the current threats and war states
void CvMilitaryAI::UpdateOperations(int iNavySize)
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("UpdateOperations, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	int iOperationID;
	int iNumRequiredSlots;
	int iLandReservesUsed;
	int iFilledSlots;

	int iPlayerLoop;
	PlayerTypes eLoopPlayer;
	WarStateTypes eWarState;
	CvAIOperation* pOperation;
	const bool bWarArmies = UsesWarArmies();
	const bool bNavalArmies = bWarArmies && GC.getSP_ARMY_SHIPS() >= 2;
	const bool bHomeAlarm = bWarArmies && IsNeededAtHome();

	MilitaryAIStrategyTypes eStrategyBarbs = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_ERADICATE_BARBARIANS");
	MilitaryAIStrategyTypes eStrategyFightAWar = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_AT_WAR");
	MilitaryAIStrategyTypes eBuildCriticalDefenses = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_EMPIRE_DEFENSE_CRITICAL");

	// SEE IF THERE ARE OPERATIONS THAT NEED TO BE ABORTED

	ReviewBarbarianSiege();

	// Are we willing to risk pressing forward vs. barbarians?
	bool bWillingToAcceptRisk = (m_iTotalThreatWeight / 2) < GetBarbarianThreatTotal();
	if(m_pPlayer->GetPlayerTraits()->GetLandBarbarianConversionPercent() > 0)
	{
		bWillingToAcceptRisk = true;
	}

	// if they have one of our civilians
	CvPlayerAI& BarbPlayer = GET_PLAYER(BARBARIAN_PLAYER);
	CvUnit* pLoopUnit = NULL;
	int iBarbLoop;
	for (pLoopUnit = BarbPlayer.firstUnit(&iBarbLoop); pLoopUnit != NULL; pLoopUnit = BarbPlayer.nextUnit(&iBarbLoop))
	{
		if (pLoopUnit->GetOriginalOwner() == m_pPlayer->GetID() && (pLoopUnit->AI_getUnitAIType() == UNITAI_SETTLE || pLoopUnit->AI_getUnitAIType() == UNITAI_WORKER))
		{
			bWillingToAcceptRisk = true;
			break;
		}
	}

	//
	// Operations vs. Barbarians
	//
	// If have aborted the eradicate barbarian strategy or if the threat level from civs is significantly higher than from barbs, we better abort all of them
	if(!IsUsingStrategy(eStrategyBarbs) || IsUsingStrategy(eStrategyFightAWar) || !bWillingToAcceptRisk)
	{
		bool bFoundOneToDelete = true;
		while(bFoundOneToDelete)
		{
			bFoundOneToDelete = false;
			if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_DESTROY_BARBARIAN_CAMP, &iOperationID))
			{
				m_pPlayer->getAIOperation(iOperationID)->Kill(AI_ABORT_WAR_STATE_CHANGE);
				bFoundOneToDelete = true;
			}
		}
	}

	//
	// Operation vs. Other Civs
	//
	// Are our wars over?
	if(!IsUsingStrategy(eStrategyFightAWar))
	{
		bool bFoundOneToDelete = true;
		while(bFoundOneToDelete)
		{
			bFoundOneToDelete = false;
			pOperation = FindWarOperation(AI_OPERATION_BASIC_CITY_ATTACK);
			if(pOperation)
			{
				pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
				bFoundOneToDelete = true;
			}
			if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_PILLAGE_ENEMY, &iOperationID))
			{
				m_pPlayer->getAIOperation(iOperationID)->Kill(AI_ABORT_WAR_STATE_CHANGE);
				bFoundOneToDelete = true;
			}
			if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_RAPID_RESPONSE, &iOperationID))
			{
				m_pPlayer->getAIOperation(iOperationID)->Kill(AI_ABORT_WAR_STATE_CHANGE);
				bFoundOneToDelete = true;
			}
			if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_CITY_CLOSE_DEFENSE, &iOperationID))
			{
				m_pPlayer->getAIOperation(iOperationID)->Kill(AI_ABORT_WAR_STATE_CHANGE);
				bFoundOneToDelete = true;
			}
			pOperation = FindWarOperation(AI_OPERATION_NAVAL_ATTACK);
			if(pOperation)
			{
				pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
				bFoundOneToDelete = true;
			}
		}
	}

	else
	{
		// Are any of our strategies inappropriate given the type of war we are fighting
		for(iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
		{
			eLoopPlayer = (PlayerTypes) iPlayerLoop;

			// Is this a player we have relations with?
			if(eLoopPlayer != m_pPlayer->GetID() && m_pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer))
			{
				// If we've made peace with this player, abort all operations related to him
				// slewis - added the check for STATE_ALL_WARS_LOSING so that if the player is losing all wars, that they will cancel scheduled attacks
				const bool bArmyFront = bWarArmies && GET_TEAM(m_pPlayer->getTeam()).isAtWar(GET_PLAYER(eLoopPlayer).getTeam());
				if(GET_TEAM(m_pPlayer->getTeam()).isForcePeace(GET_PLAYER(eLoopPlayer).getTeam()) ||
				        (!bArmyFront && m_pPlayer->GetDiplomacyAI()->GetStateAllWars() == STATE_ALL_WARS_LOSING))
				{
					pOperation = GetSneakAttackOperation(eLoopPlayer);
					if(pOperation)
					{
						pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
					}
					pOperation = GetBasicAttackOperation(eLoopPlayer);
					if(pOperation)
					{
						pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
					}
					pOperation = GetShowOfForceOperation(eLoopPlayer);
					if(pOperation)
					{
						pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
					}
					pOperation = GetPureNavalAttackOperation(eLoopPlayer);
					if(pOperation)
					{
						pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
					}
				}

				// Do not release defenders or cancel the force we are about to assess because of an unseen army.
				eWarState = bArmyFront ? (bHomeAlarm ? WAR_STATE_DEFENSIVE : WAR_STATE_CALM) : m_pPlayer->GetDiplomacyAI()->GetWarState(eLoopPlayer);
				switch(eWarState)
				{
					// If we are dominant, shouldn't be running a defensive strategy
				case WAR_STATE_NEARLY_WON:
				case WAR_STATE_OFFENSIVE:
					if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_RAPID_RESPONSE, &iOperationID))
					{
						pOperation = m_pPlayer->getAIOperation(iOperationID);
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_CITY_CLOSE_DEFENSE, &iOperationID))
					{
						pOperation = m_pPlayer->getAIOperation(iOperationID);
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					break;

					// If we are losing, make sure attacks are not running
				case WAR_STATE_DEFENSIVE:
					pOperation = FindWarOperation(AI_OPERATION_BASIC_CITY_ATTACK);
					if(pOperation)
					{
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_PILLAGE_ENEMY, &iOperationID))
					{
						pOperation = m_pPlayer->getAIOperation(iOperationID);
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					pOperation = FindWarOperation(AI_OPERATION_NAVAL_ATTACK);
					if(pOperation)
					{
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					break;

					// If nearly defeated, call off all operations in enemy territory
				case WAR_STATE_NEARLY_DEFEATED:
					pOperation = FindWarOperation(AI_OPERATION_BASIC_CITY_ATTACK);
					if(pOperation)
					{
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_PILLAGE_ENEMY, &iOperationID))
					{
						pOperation = m_pPlayer->getAIOperation(iOperationID);
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					pOperation = FindWarOperation(AI_OPERATION_NAVAL_ATTACK);
					if(pOperation)
					{
						if(pOperation->GetEnemy() == eLoopPlayer)
						{
							pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
						}
					}
					break;

				case WAR_STATE_CALM:
				case WAR_STATE_STALEMATE:
				default:
					break;
				}
			}
		}

		// Are there city defense operations for cities that no longer need defending?
		CvCity* pLoopCity;
		int iLoop;
		for(pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
		{
			if(bWarArmies ? !bHomeAlarm : pLoopCity->getThreatValue() == 0)
			{
				if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_CITY_CLOSE_DEFENSE, &iOperationID, NO_PLAYER, pLoopCity->plot()))
				{
					pOperation = m_pPlayer->getAIOperation(iOperationID);
					pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
				}
			}
		}

		// Are we running a rapid response tactic and the overall threat level is very low?
		if(bWarArmies ? !bHomeAlarm : m_iTotalThreatWeight <= GC.getAI_MILITARY_THREAT_WEIGHT_MAJOR())
		{
			if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_RAPID_RESPONSE, &iOperationID))
			{
				pOperation = m_pPlayer->getAIOperation(iOperationID);
				pOperation->Kill(AI_ABORT_WAR_STATE_CHANGE);
			}
		}
	}

	// The replacement budget and the defense strategy are current. Existing sieges have first choice of the troops we can spare
	if(UsesWarArmies() && m_kArmies.CountRunning() > 0 && !IsNeededAtHome())
	{
		ReinforceSieges();
	}

	RaidCheck kRaid;

	// SEE WHAT OPERATIONS WE SHOULD ADD
	//
	// Sieges of barbarian cities. In a war they come after the operations against civilizations
	//
	if(!IsUsingStrategy(eStrategyFightAWar))
	{
		StartBarbarianSiege(kRaid);
	}

	//
	// Operation vs. Barbarians
	//
	// If running the eradicate barbarian strategy, the threat is low (no higher than 1 major threat), we're not at war, /*and we have enough units*/, then launch a new operation.
	// Which one is based on whether or not we saw any barbarian camps
	if(IsUsingStrategy(eStrategyBarbs) && !IsUsingStrategy(eStrategyFightAWar) && !IsUsingStrategy(eBuildCriticalDefenses) && !m_pPlayer->haveAIOperationOfType(AI_OPERATION_DESTROY_BARBARIAN_CAMP)
	        && bWillingToAcceptRisk && GetBarbarianSiege() == NULL && !HasKingHunt(m_kArmies))
	{
		// We should have AI build for this
		m_pPlayer->addAIOperation(AI_OPERATION_DESTROY_BARBARIAN_CAMP);
	}

	//
	// Operation vs. Other Civs
	//
	// If at war, consider launching an operation
	if(IsUsingStrategy(eStrategyFightAWar))
	{
		// check nuke launches
		// Loop through each enemy
		for(iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
		{
			eLoopPlayer = (PlayerTypes) iPlayerLoop;

			// Is this a player we have relations with?
			if(eLoopPlayer != m_pPlayer->GetID() && m_pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer))
			{
				bool bLaunchNuke = false;
				// only evaluate nukes when we have nukes and we've declared war on someone
				if (m_pPlayer->getNumNukeUnits() > 0 && GET_TEAM(m_pPlayer->getTeam()).isAtWar(GET_PLAYER(eLoopPlayer).getTeam())) 
				{
					// they nuked us, so we can nuke them.
					if (m_pPlayer->GetDiplomacyAI()->GetNumTimesNuked(eLoopPlayer) > 0)
					{	
						bLaunchNuke = true;
					}
					// if we already nuked them, uhhh, keep it up!
					else if (GET_PLAYER(eLoopPlayer).GetDiplomacyAI()->GetNumTimesNuked(m_pPlayer->GetID()) > 0)
					{
						bLaunchNuke = true;
					}
					else 
					{
						bool bRollForNuke = false;
						WarProjectionTypes eLastWarProjection = m_pPlayer->GetDiplomacyAI()->GetLastWarProjection(eLoopPlayer);
						WarProjectionTypes eCurrentWarProjection = m_pPlayer->GetDiplomacyAI()->GetWarProjection(eLoopPlayer);
						if (eCurrentWarProjection == WAR_PROJECTION_DESTRUCTION)
						{
							// roll every turn
							bRollForNuke = true;
						}
						else if (eCurrentWarProjection != WAR_PROJECTION_UNKNOWN && eCurrentWarProjection != NO_WAR_PROJECTION_TYPE && 
							eLastWarProjection != WAR_PROJECTION_UNKNOWN && eLastWarProjection != NO_WAR_PROJECTION_TYPE && 
							eCurrentWarProjection < eLastWarProjection)
						{
							// roll for nukes!
							bRollForNuke = true;
						}

						if (bRollForNuke)
						{
							int iFlavorNuke = m_pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_USE_NUKE"));
							int iRoll  = GC.getGame().getJonRandNum(10, "Roll to see if we're going to nuke!");
							int iRoll2 = GC.getGame().getJonRandNum(10, "Second roll to see if we're going to nuke!");
							if (iRoll < iFlavorNuke && iRoll2 < iFlavorNuke)
							{
								bLaunchNuke = true;
							}
						}
					}
				}

				if (bLaunchNuke)
				{
					RequestNukeAttack(eLoopPlayer);
				}

			}
		}

		// if we're not considered to be losing all wars, then consider launching operations against other civs
		if (bWarArmies ? !IsNeededAtHome() : m_pPlayer->GetDiplomacyAI()->GetStateAllWars() != STATE_ALL_WARS_LOSING)
		{
			// At level two this single shortlist also replaces the two older wartime naval searches
			if (bWarArmies)
			{
				HandOverSneakAttack(kRaid);
				StartWarArmy(kRaid, iNavySize);
			}

			static CvWeightedVector<CvMilitaryTarget, SAFE_ESTIMATE_NUM_CITIES* 10, true> weightedTargetList;
			weightedTargetList.clear();

			// make list of scores for each player
			for (iPlayerLoop = 0; !bNavalArmies && iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
			{
				eLoopPlayer = (PlayerTypes)iPlayerLoop;
				TargetValueTypes eTargetType = NO_TARGET_VALUE;
				if (bWarArmies ? !IsArmyEnemy(eLoopPlayer) : !IsAttackWanted(*m_pPlayer, eLoopPlayer, eTargetType))
				{
					continue;
				}

				CvMilitaryTarget target;
				int iScore;
				target = bWarArmies ? FindKnownNavalTarget(eLoopPlayer, false, &iScore) : FindBestAttackTarget(AI_OPERATION_BASIC_CITY_ATTACK, eLoopPlayer, &iScore);
				if(target.m_pTargetCity)
				{
					if(bWarArmies && !target.m_bAttackBySea)
					{
						continue;
					}
					int iNumUnitsWillingBuild = 1;
					if(target.m_bAttackBySea)
					{
						iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_NAVAL_INVASION, true, &iNumRequiredSlots, &iLandReservesUsed);
						if((iNumRequiredSlots - iFilledSlots) > iNumUnitsWillingBuild || iLandReservesUsed > LandAvailableForInvasion(eLoopPlayer))
						{
							continue;
						}
					}
					else
					{
						iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, (GC.getGame().getHandicapInfo().GetID() > 4 && !(GC.getMap().GetAIMapHint() & 1)) ? MUFORMATION_BIGGER_CITY_ATTACK_FORCE : MUFORMATION_BASIC_CITY_ATTACK_FORCE, false, &iNumRequiredSlots, &iLandReservesUsed);
						if((iNumRequiredSlots - iFilledSlots) > iNumUnitsWillingBuild || iLandReservesUsed > GetLandReservesAvailable())
						{
							continue;
						}
					}
				}
				else
				{
					continue;
				}

				// add logic in here for current war state
				int iAdjustedByTargetValueScore = bWarArmies ? iScore : iScore * eTargetType;
				weightedTargetList.push_back(target, iAdjustedByTargetValueScore);
			}

			// roll from list of players
			// make sure the list has something in it
			if(weightedTargetList.size() != 0)
			{
				weightedTargetList.SortItems();
				LogAttackTargets(AI_OPERATION_BASIC_CITY_ATTACK, m_pPlayer->GetID(), weightedTargetList);

				if(weightedTargetList.GetTotalWeight() > 0)
				{
					RandomNumberDelegate fcn;
					fcn = MakeDelegate(&GC.getGame(), &CvGame::getJonRandNum);
					CvMilitaryTarget chosenTarget = weightedTargetList.ChooseByWeight(&fcn, "Choosing attack target by weight");

					// declare that attack
					RequestSpecificAttack(chosenTarget, 1);

					LogChosenTarget(AI_OPERATION_BASIC_CITY_ATTACK, m_pPlayer->GetID(), chosenTarget);
				}
			}

			/*
			for(iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
			{
				eLoopPlayer = (PlayerTypes) iPlayerLoop;

				// Is this a player we have relations with?
				if(eLoopPlayer != m_pPlayer->GetID() && m_pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer))
				{
					eWarState = m_pPlayer->GetDiplomacyAI()->GetWarState(eLoopPlayer);

					switch(eWarState)
					{
						// If roughly equal in number, let's try to annoy him with raids
					case WAR_STATE_STALEMATE:
						//iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_FAST_PILLAGERS, false, &iNumRequiredSlots, &iLandReservesUsed);

						//// Not willing to build units to get this off the ground
						//if(iFilledSlots >= iNumRequiredSlots && iLandReservesUsed <= GetLandReservesAvailable())
						//{
						//	m_pPlayer->addAIOperation(AI_OPERATION_PILLAGE_ENEMY, eLoopPlayer);
						//}
						//break;

						// If we are dominant, time to take down one of his cities
					case WAR_STATE_NEARLY_WON:
					case WAR_STATE_OFFENSIVE:
						RequestBasicAttack(eLoopPlayer, 1);
						break;

						// No one near the other, let's look at a strength comparison before deciding what to do
					case WAR_STATE_CALM:
						{
							bool bRequestAttack = false;

							// slewis - add callbacks here to see if we need to attack anyways
							StrengthTypes eMilitaryStrength = m_pPlayer->GetDiplomacyAI()->GetPlayerMilitaryStrengthComparedToUs(eLoopPlayer);

							bool bAttackAnyway = true;

							if(eMilitaryStrength <= STRENGTH_AVERAGE || bAttackAnyway)
							{
								TargetValueTypes eTargetType = m_pPlayer->GetDiplomacyAI()->GetPlayerTargetValue(eLoopPlayer);
								if(eTargetType > TARGET_VALUE_IMPOSSIBLE)
								{
									bRequestAttack = true;
								}
							}

							if(bRequestAttack)
							{
								RequestBasicAttack(eLoopPlayer, 1);
							}
							//else
							//{
							//	iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_FAST_PILLAGERS, false, &iNumRequiredSlots, &iLandReservesUsed);

							//	// Not willing to build units to get this off the ground
							//	if(iFilledSlots >= iNumRequiredSlots && iLandReservesUsed <= GetLandReservesAvailable())
							//	{
							//		m_pPlayer->addAIOperation(AI_OPERATION_PILLAGE_ENEMY, eLoopPlayer);
							//	}
							//}
						}

					case WAR_STATE_DEFENSIVE:
					case WAR_STATE_NEARLY_DEFEATED:
						{
							//CvCity *pThreatenedCity;
							//int iOperationID;

							//// Start by seeing if we have a city that needs defense
							//for (int iI = 0; iI < m_pPlayer->getNumCities(); iI++)
							//{
							//	pThreatenedCity = GetMostThreatenedCity(iI);
							//	if (pThreatenedCity == NULL)
							//	{
							//		break;
							//	}

							//	// Do we already have an operation protecting this city?
							//	if (!m_pPlayer->haveAIOperationOfType(AI_OPERATION_CITY_CLOSE_DEFENSE, &iOperationID, NO_PLAYER, pThreatenedCity->plot()))
							//	{
							//		iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_CLOSE_CITY_DEFENSE, false, &iNumRequiredSlots);

							//		// Not willing to build units to get this off the ground
							//		if (iFilledSlots >= iNumRequiredSlots)
							//		{
							//			m_pPlayer->addAIOperation(AI_OPERATION_CITY_CLOSE_DEFENSE, eLoopPlayer);
							//		}
							//	}
							//}

							//// With any extra defensive bandwidth let's add rapid response forces
							//iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_RAPID_RESPONSE_FORCE, false, &iNumRequiredSlots);

							//// Not willing to build units to get this off the ground
							//if (iFilledSlots >= iNumRequiredSlots)
							//{
							//	m_pPlayer->addAIOperation(AI_OPERATION_RAPID_RESPONSE, eLoopPlayer);
							//}
						}
						break;

					default:
						break;
					}
				}
			}*/
		}
	
		// The field choice above already considered fleets, even if all of its estimates failed
		const bool bCanSail = !bNavalArmies && (!bWarArmies || !IsNeededAtHome());
		for(iPlayerLoop = 0; bCanSail && iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
		{
			eLoopPlayer = (PlayerTypes) iPlayerLoop;
			if(bWarArmies ? IsArmyEnemy(eLoopPlayer) :
			        (eLoopPlayer != m_pPlayer->GetID() && m_pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer) &&
			         m_pPlayer->GetDiplomacyAI()->GetWarState(eLoopPlayer) != NO_WAR_STATE_TYPE))
			{
				// Naval operations as part of a war effort, but only one at a time
				bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(AI_OPERATION_PURE_NAVAL_CITY_ATTACK, &iOperationID, NO_PLAYER);
				if (!bHasOperationUnderway)
				{
					RequestPureNavalAttack(eLoopPlayer, 1);
				}
			}
		}

		StartBarbarianSiege(kRaid);
	}

	StartNavalPatrols(eStrategyBarbs, eStrategyFightAWar);
	if(kRaid.bLandChecked && !kRaid.bBlocked && UsesWarArmies() && GC.getSP_ARMY_RAIDS() > 0 && !IsNeededAtHome())
	{
		FindRaid();
	}
}

/// Support operations keep their first choice of units and may finish early without skipping the raid decision
void CvMilitaryAI::StartNavalPatrols(MilitaryAIStrategyTypes eStrategyBarbs, MilitaryAIStrategyTypes eStrategyFightAWar)
{
	int iOperationID, iFilledSlots, iNumRequiredSlots;
	//
	// Naval operations (vs. opportunity targets)
	//
	// Total number of these operations can't exceed (FLAVOR_NAVAL / 2)
	int iFlavorNaval = m_pPlayer->GetFlavorManager()->GetPersonalityIndividualFlavor((FlavorTypes)GC.getInfoTypeForString("FLAVOR_NAVAL"));
	int iNumSuperiority = m_pPlayer->numOperationsOfType(AI_OPERATION_NAVAL_SUPERIORITY);
	int iNumBombard = m_pPlayer->numOperationsOfType(AI_OPERATION_NAVAL_BOMBARDMENT);
	int iMaxOperations = iFlavorNaval / 2;
	if(GC.getMap().GetAIMapHint() & 1)
	{
		iMaxOperations *= 2;
	}

	if((iNumSuperiority + iNumBombard) <= iMaxOperations)
	{
		iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_NAVAL_SQUADRON, true, &iNumRequiredSlots);

		// Not willing to build units to get this off the ground
		if(iFilledSlots >= iNumRequiredSlots)
		{
			// If I have a colonization operation underway, start up naval superiority as extra escorts
			if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_QUICK_COLONIZE, &iOperationID))
			{
				m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_SUPERIORITY, NO_PLAYER);
				return;
			}
			else if (IsUsingStrategy(eStrategyFightAWar))
			{
				m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_SUPERIORITY, NO_PLAYER);
				return;
			}
		}

		iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, MUFORMATION_NAVAL_BOMBARDMENT, true, &iNumRequiredSlots);

		// Not willing to build units to get this off the ground
		if(iFilledSlots >= iNumRequiredSlots)
		{
			// If fighting off barbarians, start naval bombardment, but only if don't have one
			if(iNumBombard == 0 && IsUsingStrategy(eStrategyBarbs))
			{
				m_pPlayer->addAIOperation(AI_OPERATION_NAVAL_BOMBARDMENT, NO_PLAYER);
				return;
			}
		}
	}
}

/// Spend money on units/buildings for military contingencies
//  NOTE: The defensive side of this is done in dominance zone processing in the Tactical AI; this is spending to speed operations
void CvMilitaryAI::MakeEmergencyPurchases()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("MakeEmergencyPurchases, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	CvAIOperation* nextOp;

	// Are we winning all the wars we are in?
	MilitaryAIStrategyTypes eStrategyAtWar = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_AT_WAR");
	if(!IsUsingStrategy(eStrategyAtWar) || m_pPlayer->GetDiplomacyAI()->GetStateAllWars() == STATE_ALL_WARS_WINNING)
	{
		// Is there an operation waiting for one more unit?
		nextOp = m_pPlayer->getFirstAIOperation();
		while(nextOp != NULL)
		{
			if(nextOp->HasOneMoreSlotToFill())
			{
				// Can we buy a unit to fill that slot?
				if(nextOp->BuyFinalUnit())
				{
					break;
				}
			}
			nextOp = m_pPlayer->getNextAIOperation();
		}
	}
}

/// Spend money on units/buildings to supply units that can fuel future military operations
void CvMilitaryAI::MakeOffensivePurchases()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("MakeOffensivePurchases, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	if (m_pPlayer->isMinorCiv())
	{
		return;
	}

	// Are we winning all the wars we are in?
	MilitaryAIStrategyTypes eStrategyAtWar = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_AT_WAR");
	if(!IsUsingStrategy(eStrategyAtWar) || m_pPlayer->GetDiplomacyAI()->GetStateAllWars() == STATE_ALL_WARS_WINNING)
	{
		// Do we have a high offensive personality flavor and our military could be larger?
		if (m_pPlayer->GetFlavorManager()->GetPersonalityIndividualFlavor((FlavorTypes)GC.getInfoTypeForString("FLAVOR_OFFENSE")) >= 7 &&
			(GetPercentOfRecommendedMilitarySize() < 100 || m_eNavalDefenseState > DEFENSE_STATE_ENOUGH))
		{
			// Do we have operations running (if so let them recruit the units)?
			if (GetArmyBeingBuilt() == NO_ARMY_TYPE)
			{
				CvCity *pCity = m_pPlayer->getCapitalCity();
				if (pCity == NULL)
				{
					return;
				}

				// Do we need naval units most?
				bool bNeedNaval = m_eNavalDefenseState > m_eLandDefenseState;
				if (bNeedNaval)
				{
					// Get a different city if capital is not coastal
					if (!pCity->isCoastal())
					{
						CvCity* pLoopCity;
						int iCityLoop;
						bNeedNaval = false;
						for(pLoopCity = m_pPlayer->firstCity(&iCityLoop); pLoopCity != NULL && !bNeedNaval; pLoopCity = m_pPlayer->nextCity(&iCityLoop))
						{
							if(pLoopCity->isCoastal())
							{
								bNeedNaval = true;
								pCity = pLoopCity;
							}
						}
					}
				}

				if (bNeedNaval)
				{
					BuyEmergencyUnit(pCity, DOMAIN_SEA, UNITAI_ASSAULT_SEA, UNITAI_ATTACK_SEA);
				}
				else
				{
					if (m_iNumMeleeLandUnits <= m_iNumRangedLandUnits)
					{
						BuyEmergencyUnit(pCity, DOMAIN_LAND, UNITAI_FAST_ATTACK, UNITAI_ATTACK, UNITAI_DEFENSE);
					}
					else
					{
						BuyEmergencyUnit(pCity, DOMAIN_LAND, UNITAI_CITY_BOMBARD, UNITAI_RANGED);
					}
				}
			}
		}
	}
}

void CvMilitaryAI::RequestImprovements()
{

}

/// Delete older units no longer needed by military AI
void CvMilitaryAI::DisbandObsoleteUnits()
{
	AI_PERF_FORMAT("Military-AI-perf.csv", ("DisbandObsoleteUnits, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	bool bInDeficit = false;
	bool bConquestGrandStrategy = false;
	UnitHandle pNavalUnit;
	UnitHandle pLandUnit;
	int iNavalScore = MAX_INT;
	int iLandScore = MAX_INT;

	// Don't do this if at war
	if(GetNumberCivsAtWarWith() > 0)
	{
		return;
	}

	// Don't do this if we're a minor civ
	if(m_pPlayer->isMinorCiv())
	{
		return;
	}

	// Are we running at a deficit?
	EconomicAIStrategyTypes eStrategyLosingMoney = (EconomicAIStrategyTypes) GC.getInfoTypeForString("ECONOMICAISTRATEGY_LOSING_MONEY");
	bInDeficit = m_pPlayer->GetEconomicAI()->IsUsingStrategy(eStrategyLosingMoney);

	int iGoldSpentOnUnits = m_pPlayer->GetTreasury()->GetExpensePerTurnUnitMaintenance();
	int iAverageGoldPerUnit = iGoldSpentOnUnits / (max(1,m_pPlayer->getNumUnits()));

	// if our units maintenance cost is high we may want to scrap some obsolete stuff
	bInDeficit = bInDeficit || iAverageGoldPerUnit > 5;

	// Are we running anything other than the Conquest Grand Strategy?
	AIGrandStrategyTypes eConquestGrandStrategy = (AIGrandStrategyTypes) GC.getInfoTypeForString("AIGRANDSTRATEGY_CONQUEST");
	if(eConquestGrandStrategy != NO_AIGRANDSTRATEGY)
	{
		if(m_pPlayer->GetGrandStrategyAI()->GetActiveGrandStrategy() == eConquestGrandStrategy)
		{
			bConquestGrandStrategy = true;
		}
	}

	// Look for obsolete land units if in deficit or have sufficient units
	if(bInDeficit || (m_eLandDefenseState <= DEFENSE_STATE_NEUTRAL && !bConquestGrandStrategy))
	{
		pLandUnit = FindBestUnitToScrap(true /*bLand*/, false /*bDeficitForcedDisband*/, iLandScore);
	}

	// Look for obsolete naval units if in deficit or have sufficient units
	if(bInDeficit || (m_eNavalDefenseState <= DEFENSE_STATE_NEUTRAL && !bConquestGrandStrategy))
	{
		pNavalUnit = FindBestUnitToScrap(false/*bNaval*/, false /*bDeficitForcedDisband*/, iNavalScore);
	}

	if(iLandScore < MAX_INT && (m_eLandDefenseState <= m_eNavalDefenseState || iLandScore <= iNavalScore))
	{
		if(pLandUnit)
		{
			pLandUnit->scrap();
			LogScrapUnit(pLandUnit, bInDeficit, bConquestGrandStrategy);
		}
	}
	else if(iNavalScore < MAX_INT)
	{
		if(pNavalUnit)
		{
			pNavalUnit->scrap();
			LogScrapUnit(pNavalUnit, bInDeficit, bConquestGrandStrategy);
		}
	}
}

/// Do we have the forces at hand for an attack?
bool CvMilitaryAI::IsAttackReady(MultiunitFormationTypes eFormation, AIOperationTypes eOperationType) const
{
	int iOperationID;

	// Do we already have an operation of this type that is building units?
	bool bHasOperationUnderway = m_pPlayer->haveAIOperationOfType(eOperationType, &iOperationID, NO_PLAYER);
	if (bHasOperationUnderway)
	{
		if (m_pPlayer->getAIOperation(iOperationID)->GetOperationState() != AI_OPERATION_STATE_RECRUITING_UNITS)
		{
			return false;
		}
	}

	int iNumRequiredSlots = 0;
	int iLandReservesUsed = 0;
	int iFilledSlots = 0;

	bool bRequiresNavalMoves = false;
	if(eFormation == MUFORMATION_NAVAL_INVASION || eFormation == MUFORMATION_NAVAL_SQUADRON || eFormation == MUFORMATION_CITY_STATE_INVASION || eFormation == MUFORMATION_PURE_NAVAL_CITY_ATTACK)
	{
		bRequiresNavalMoves = true;
	}

	iFilledSlots = MilitaryAIHelpers::NumberOfFillableSlots(m_pPlayer, eFormation, bRequiresNavalMoves, &iNumRequiredSlots, &iLandReservesUsed);
	if(iFilledSlots >= iNumRequiredSlots)
	{
		return true;
	}
	else
	{
		return false;
	}
}

/// Score the strength of the units for a domain; best candidate to scrap (with lowest score) is returned. Only supports land and naval units
UnitHandle CvMilitaryAI::FindBestUnitToScrap(bool bLand, bool bDeficitForcedDisband, int& iReturnedScore)
{
	CvUnit* pLoopUnit;
	int iUnitLoop;
	UnitHandle pBestUnit;
	int iScore;
	int iBestScore = MAX_INT;

	for(pLoopUnit = m_pPlayer->firstUnit(&iUnitLoop); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iUnitLoop))
	{
		bool bSkipThisOne = false;

		if(!pLoopUnit->IsCombatUnit() || pLoopUnit->IsNoAutoDisband())
		{
			continue;
		}

		if(bLand && pLoopUnit->getDomainType() != DOMAIN_LAND)
		{
			continue;
		}

		if(!bLand && pLoopUnit->getDomainType() != DOMAIN_SEA)
		{
			continue;
		}

		// Following checks are for the case where the AI is trying to decide if it is a good idea to disband this unit (as opposed to when the game is FORCING the player to disband one)
		if(!bDeficitForcedDisband)
		{
			if(bLand && m_eLandDefenseState == DEFENSE_STATE_CRITICAL)
			{
				continue;
			}
			else if(!bLand && m_eNavalDefenseState == DEFENSE_STATE_CRITICAL)
			{
				continue;
			}

			// Is it in an army?
			if(pLoopUnit->getArmyID() != FFreeList::INVALID_INDEX || CvCivArmies::IsCommanded(*pLoopUnit))
			{
				continue;
			}

			// Can I still build this unit? If so too new to scrap
			if(bLand && m_pPlayer->canTrain(pLoopUnit->getUnitType(), false /*bContinue*/, false /*bTestVisible*/, true /*bIgnoreCost*/))
			{
				continue;
			}

			// Is this a unit who has an obsolete tech that I have researched?
			CvUnitEntry& pUnitInfo = pLoopUnit->getUnitInfo();
			if((TechTypes)pUnitInfo.GetObsoleteTech() == NO_TECH)
			{
				continue;
			}

			if(!GET_TEAM(m_pPlayer->getTeam()).GetTeamTechs()->HasTech((TechTypes)(pUnitInfo.GetObsoleteTech())))
			{
				continue;
			}

			// Is this unit's INTRINSIC power less than half that of the best unit I can build for this domain?
			if((pLoopUnit->getUnitInfo().GetPower() * 2) >= GetPowerOfStrongestBuildableUnit(pLoopUnit->getDomainType()))
			{
				continue;
			}

			// Does this unit's upgrade require a resource?
			UnitTypes eUpgradeUnit = pLoopUnit->GetUpgradeUnitType();
			if(eUpgradeUnit != NO_UNIT)
			{
				CvUnitEntry* pUpgradeUnitInfo = GC.GetGameUnits()->GetEntry(eUpgradeUnit);
				if(pUpgradeUnitInfo != NULL)
				{
					for(int iResourceLoop = 0; iResourceLoop < GC.getNumResourceInfos() && !bSkipThisOne; iResourceLoop++)
					{
						ResourceTypes eResource = (ResourceTypes) iResourceLoop;
						int iNumResourceNeeded = pUpgradeUnitInfo->GetResourceQuantityRequirement(eResource);

						if(iNumResourceNeeded > 0)
						{
							if(m_pPlayer->getNumResourceTotal(eResource) > 0)
							{
								if(bLand && m_eLandDefenseState > DEFENSE_STATE_NEUTRAL)
								{
									bSkipThisOne  = true;    // We'll wait and try to upgrade this one, our unit count isn't that bad
								}
								else if(!bLand && m_eNavalDefenseState > DEFENSE_STATE_NEUTRAL)
								{
									bSkipThisOne  = true;    // We'll wait and try to upgrade this one, our unit count isn't that bad
								}
							}
						}
					}
				}
			}
		}

		// Can I scrap this unit?
		if(!bSkipThisOne && pLoopUnit->canScrap())
		{
			iScore = pLoopUnit->GetPower();

			if(iScore < iBestScore)
			{
				iBestScore = iScore;
				iReturnedScore = iBestScore;
				pBestUnit = pLoopUnit;
			}
		}
	}

	return pBestUnit;
}

/// Which unit should be built next for our army
UnitTypes CvMilitaryAI::GetUnitForArmy(CvCity* pCity) const
{
	if(m_eArmyTypeBeingBuilt == NO_ARMY_TYPE)
	{
		return NO_UNIT;
	}

	// Look for required units first
	MultiunitFormationTypes eFormation;
	if(m_eArmyTypeBeingBuilt == ARMY_TYPE_NAVAL_INVASION)
	{
		eFormation = MUFORMATION_NAVAL_INVASION;
	}
	else
	{
		eFormation = (GC.getGame().getHandicapInfo().GetID() > 4 && !(GC.getMap().GetAIMapHint() & 1)) ? MUFORMATION_BIGGER_CITY_ATTACK_FORCE : MUFORMATION_BASIC_CITY_ATTACK_FORCE;
	}
	UnitAITypes eUnitAIType = MilitaryAIHelpers::FirstSlotCityCanFill(m_pPlayer, eFormation, (m_eArmyTypeBeingBuilt == ARMY_TYPE_NAVAL_INVASION), pCity->isCoastal(), false /*bSecondaryUnit*/);
	UnitTypes eType = pCity->GetCityStrategyAI()->GetUnitProductionAI()->RecommendUnit(eUnitAIType);
	if(eType == NO_UNIT)
	{
		eUnitAIType = MilitaryAIHelpers::FirstSlotCityCanFill(m_pPlayer, eFormation, (m_eArmyTypeBeingBuilt == ARMY_TYPE_NAVAL_INVASION), pCity->isCoastal(), true /*bSecondaryUnit*/);
		eType = pCity->GetCityStrategyAI()->GetUnitProductionAI()->RecommendUnit(eUnitAIType);
	}
	return eType;
}

/// Do we want to move this air unit to a new base?
bool CvMilitaryAI::WillAirUnitRebase(CvUnit* pUnit) const
{
	CvPlot* pUnitPlot = pUnit->plot();

	CvPlot* pBestPlot = NULL;

	// Is this unit in a base in danger?
	bool bNeedsToMove = false;
	if (pUnitPlot->isCity())
	{
#if defined(MOD_AI_SMART_V3)
		// Don't force move from a city only because has 20% + damage, wait until damage more than half...
		int iDivisor = MOD_AI_SMART_V3 ? 2 : 5;
		if (pUnitPlot->getPlotCity()->getDamage() > (pUnitPlot->getPlotCity()->GetMaxHitPoints() / iDivisor))
#else
		if (pUnitPlot->getPlotCity()->getDamage() > (pUnitPlot->getPlotCity()->GetMaxHitPoints() / 5))
#endif
		{
			bNeedsToMove = true;
		}
	}
	else
	{
		CvUnit *pCarrier = pUnit->getTransportUnit();
		if (pCarrier)
		{
#if defined(MOD_AI_SMART_V3)
			// don't force moving out if carrier still in decent shape...
			int iDivisor = MOD_AI_SMART_V3 ? 3 : 5;
#if defined(MOD_UNITS_MAX_HP)
			if (pCarrier->getDamage() > (pCarrier->GetMaxHitPoints() / iDivisor))
#else
			if (pCarrier->getDamage() > (GC.getMAX_HIT_POINTS() / iDivisor))
#endif
#else
#if defined(MOD_UNITS_MAX_HP)
			if (pCarrier->getDamage() > (pCarrier->GetMaxHitPoints() / 5))
#else
			if (pCarrier->getDamage() > (GC.getMAX_HIT_POINTS() / 5))
#endif
#endif
			{
				bNeedsToMove = true;
			}
		}
	}

	// Is this a fighter that doesn't have any useful missions nearby
	if (pUnit->canAirPatrol(NULL) || pUnit->canAirSweep())
	{
#if defined(MOD_AI_SMART_V3)
		int iNumNearbyEnemyAirUnits = MOD_AI_SMART_V3 ? pUnit->EnemyScoreAtRange(pUnit->plot(), true) : GetNumEnemyAirUnitsInRange(pUnitPlot, pUnit->GetRange(), true /*bCountFighters*/, true /*bCountBombers*/);
#else
		int iNumNearbyEnemyAirUnits = GetNumEnemyAirUnitsInRange(pUnitPlot, pUnit->GetRange(), true /*bCountFighters*/, true /*bCountBombers*/);
#endif
		if (iNumNearbyEnemyAirUnits == 0 && !GetBestAirSweepTarget(pUnit))
		{
			bNeedsToMove = true;
		}
	}

	if (!bNeedsToMove)
	{
		return false;
	}

	// first look for open carrier slots in carriers within operations
	int iLoopUnit = 0;
	for(CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoopUnit); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoopUnit))
	{
		CvPlot* pLoopUnitPlot = pLoopUnit->plot();

#if defined(MOD_AI_SMART_V3)
		int iDivisor = MOD_AI_SMART_V3 ? 4 : 5;
#if defined(MOD_UNITS_MAX_HP)
		if(pLoopUnit->getDamage() > (pLoopUnit->GetMaxHitPoints() / iDivisor))  // this might not be a good place to land
#else
		if(pLoopUnit->getDamage() > (GC.getMAX_HIT_POINTS() / iDivisor))  // this might not be a good place to land
#endif
#else
#if defined(MOD_UNITS_MAX_HP)
		if(pLoopUnit->getDamage() > (pLoopUnit->GetMaxHitPoints() / 5))  // this might not be a good place to land
#else
		if(pLoopUnit->getDamage() > (GC.getMAX_HIT_POINTS() / 5))  // this might not be a good place to land
#endif
#endif
		{
			continue;
		}

		if (pLoopUnit->getArmyID() == FFreeList::INVALID_INDEX)
		{
			continue;
		}

		if(pBestPlot != pUnitPlot && !pUnit->canRebaseAt(pUnitPlot, pLoopUnitPlot->getX(),pLoopUnitPlot->getY()))
		{
			continue;
		}

		if(!pUnit->canLoadUnit(*pLoopUnit, *pLoopUnitPlot))
		{
			continue;
		}
		
		// Found somewhere to rebase to
		return true;
	}

	// then look for open carrier slots in carriers NOT in operations
	for(CvUnit* pLoopUnit = m_pPlayer->firstUnit(&iLoopUnit); pLoopUnit != NULL; pLoopUnit = m_pPlayer->nextUnit(&iLoopUnit))
	{
		CvPlot* pLoopUnitPlot = pLoopUnit->plot();

#if defined(MOD_AI_SMART_V3)
		int iDivisor = MOD_AI_SMART_V3 ? 4 : 5;
#if defined(MOD_UNITS_MAX_HP)
		if(pLoopUnit->getDamage() > (pLoopUnit->GetMaxHitPoints() / iDivisor))  // this might not be a good place to land
#else
		if(pLoopUnit->getDamage() > (GC.getMAX_HIT_POINTS() / iDivisor))  // this might not be a good place to land
#endif
#else
#if defined(MOD_UNITS_MAX_HP)
		if(pLoopUnit->getDamage() > (pLoopUnit->GetMaxHitPoints() / 5))  // this might not be a good place to land
#else
		if(pLoopUnit->getDamage() > (GC.getMAX_HIT_POINTS() / 5))  // this might not be a good place to land
#endif
#endif
		{
			continue;
		}

		if (pLoopUnit->getArmyID() != FFreeList::INVALID_INDEX)
		{
			continue;
		}

		if(pBestPlot != pUnitPlot && !pUnit->canRebaseAt(pUnitPlot, pLoopUnitPlot->getX(),pLoopUnitPlot->getY()))
		{
			continue;
		}

		if(!pUnit->canLoadUnit(*pLoopUnit, *pLoopUnitPlot))
		{
			continue;
		}

		// Found somewhere to rebase to
		return true;
	}

	CvCity* pLoopCity;
	int iLoopCity = 0;
	for(pLoopCity = m_pPlayer->firstCity(&iLoopCity); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoopCity))
	{
		CvPlot* pTarget = pLoopCity->plot();

#if defined(MOD_AI_SMART_V3)
		int iDivisor = MOD_AI_SMART_V3 ? 3 : 5;
		if(pLoopCity->getDamage() > (pLoopCity->GetMaxHitPoints() / iDivisor))
#else
		if(pLoopCity->getDamage() > (pLoopCity->GetMaxHitPoints() / 5))
#endif
		{
			continue;
		}

		if (pTarget != pUnitPlot && !pUnit->canRebaseAt(pUnitPlot, pTarget->getX(),pTarget->getY()))
		{
			continue;
		}

		// Found somewhere to rebase to
		return true;
	}

	return false;
}

#if defined(MOD_AI_SMART_V3)
/// AMS: Get all possible interceptions on that plot, doesn't use visibility to offset AI inability to remember air attacks.
int CvMilitaryAI::GetMaxPossibleInterceptions(CvPlot* pTargetPlot, bool bCountPercents) const
{
	int iRtnValue = 0;
	int iLoopUnit;
	CvUnit* pLoopUnit;

	// Loop through all the players
	for (int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)iI);

		if (kPlayer.isAlive() && kPlayer.GetID() != m_pPlayer->GetID())
		{
			if (atWar(kPlayer.getTeam(), m_pPlayer->getTeam()))
			{
				// Loop through their units looking for intercept capable units
				iLoopUnit = 0;
				for (pLoopUnit = kPlayer.firstUnit(&iLoopUnit); pLoopUnit != NULL; pLoopUnit = kPlayer.nextUnit(&iLoopUnit))
				{
					// Must be able to intercept this turn
					if (!pLoopUnit->isDelayedDeath() && pLoopUnit->canAirDefend() && !pLoopUnit->isInCombat() && !pLoopUnit->isOutOfInterceptions())
					{
						// Must either be a non-air Unit, or an air Unit that hasn't moved this turn and is on intercept duty
						if ((pLoopUnit->getDomainType() != DOMAIN_AIR) || !(pLoopUnit->hasMoved() && pLoopUnit->GetActivityType() == ACTIVITY_INTERCEPT))
						{
							// Test range
							if (plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTargetPlot->getX(), pTargetPlot->getY()) <= pLoopUnit->getUnitInfo().GetAirInterceptRange())
							{
								if (pLoopUnit->currInterceptionProbability() > 0)
								{
									if (bCountPercents)
										iRtnValue += pLoopUnit->currInterceptionProbability();
									else
										iRtnValue++;
								}
							}
						}
					}
				}
			}
		}
	}

	if (bCountPercents)
		iRtnValue /= 100;

	return iRtnValue;
}
#endif

/// Assess nearby enemy air assets
#if defined(MOD_AI_SMART_V3)
// Add half of unit range to the calculations.
int CvMilitaryAI::GetNumEnemyAirUnitsInRange(CvPlot* pCenterPlot, int iRange, bool bCountFighters, bool bCountBombers) const
#else
int CvMilitaryAI::GetNumEnemyAirUnitsInRange(CvPlot* pCenterPlot, int /*iRange*/, bool bCountFighters, bool bCountBombers) const
#endif
{
	int iRtnValue = 0;

	// Loop through all the players
	for(int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)iI);
		if(kPlayer.isAlive() && kPlayer.GetID() != m_pPlayer->GetID())
		{
			if (atWar(kPlayer.getTeam(), m_pPlayer->getTeam()))
			{
				// Loop through their units looking for bombers (this will allow us to find bombers on carriers also
				int iLoopUnit = 0;
				for(CvUnit* pLoopUnit = kPlayer.firstUnit(&iLoopUnit); pLoopUnit != NULL; pLoopUnit = kPlayer.nextUnit(&iLoopUnit))
				{
					if (pLoopUnit->getDomainType() == DOMAIN_AIR)
					{
#if defined(MOD_AI_SMART_V3)
						// Just to keep fighters closer to high range bombers (stealth bombers)
						int iAcceptableDistance = MOD_AI_SMART_V3 ? min(pLoopUnit->GetRange(), 12) + (iRange / 2) : 10;
						if ( plotDistance(pCenterPlot->getX(), pCenterPlot->getY(), pLoopUnit->getX(), pLoopUnit->getY()) <= iAcceptableDistance )
#else
						if ( plotDistance(pCenterPlot->getX(), pCenterPlot->getY(), pLoopUnit->getX(), pLoopUnit->getY()) <= 10 )
#endif
						{
							// Let's not factor in revealed or visible - As a human I can remember past attacks and intuit whether a bomber could be in range of the city, AIs don't have great intuition...
							if (pLoopUnit->IsAirSweepCapable() || pLoopUnit->canAirDefend())
							{
								if (bCountFighters) iRtnValue++;
							}
							else
							{
								if (bCountBombers) iRtnValue++;
							}
						}
					}
				}

				// Loop through each of their cities
				//int iLoop;
				//CvCity* pLoopCity;
				//for(pLoopCity = kPlayer.firstCity(&iLoop); pLoopCity != NULL; pLoopCity = kPlayer.nextCity(&iLoop))
				//{
				//	CvPlot *pCityPlot = pLoopCity->plot();
				//	if (pCityPlot->isRevealed(m_pPlayer->getTeam()) && plotDistance(pCenterPlot->getX(), pCenterPlot->getY(), pLoopCity->getX(), pLoopCity->getY()) <= iRange)
				//	{
				//		for (int iUnitLoop = 0; iUnitLoop < pCityPlot->getNumUnits(); iUnitLoop++)
				//		{
				//			CvUnit *pUnit = pCityPlot->getUnitByIndex(iUnitLoop);
				//			{
				//				if (pUnit->getDomainType() == DOMAIN_AIR)
				//				{
				//					if (pUnit->IsAirSweepCapable() || pUnit->canAirDefend())
				//					{
				//						if (bCountFighters) iRtnValue++;
				//					}
				//					else
				//					{
				//						if (bCountBombers) iRtnValue++;
				//					}
				//				}
				//			}
				//		}
				//	}
				//}
			}
		}
	}

	return iRtnValue;
}

/// See if this fighter has an air sweep target we like
CvPlot *CvMilitaryAI::GetBestAirSweepTarget(CvUnit* pFighter) const
{
	CvPlot *pBestTarget = NULL;
	int iBestCount = 0;

	// Loop through all the players
	for(int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)iI);
		if(kPlayer.isAlive() && kPlayer.GetID() != m_pPlayer->GetID())
		{
			if (atWar(kPlayer.getTeam(), m_pPlayer->getTeam()))
			{
				// Loop through each of their cities
				int iLoop;
				CvCity* pLoopCity;
				for(pLoopCity = kPlayer.firstCity(&iLoop); pLoopCity != NULL; pLoopCity = kPlayer.nextCity(&iLoop))
				{
					CvPlot *pCityPlot = pLoopCity->plot();
					if (pCityPlot->isVisible(m_pPlayer->getTeam()) && plotDistance(pFighter->getX(), pFighter->getY(), pLoopCity->getX(), pLoopCity->getY()) <= pFighter->GetRange())
					{
						if (pFighter->canAirSweepAt(pCityPlot->getX(), pCityPlot->getY()))
						{
							int iCountFighters = 0;

							for (int iUnitLoop = 0; iUnitLoop < pCityPlot->getNumUnits(); iUnitLoop++)
							{
								CvUnit *pUnit = pCityPlot->getUnitByIndex(iUnitLoop);
								{
									if (pUnit->getDomainType() == DOMAIN_AIR)
									{
										if (pUnit->IsAirSweepCapable() || pUnit->canAirDefend())
										{
											iCountFighters++;
										}
									}
								}
							}

							if (iCountFighters > iBestCount)
							{
								iBestCount = iCountFighters;
								pBestTarget = pCityPlot;
							}
						}
					}
				}
			}
		}
	}

	return pBestTarget;
}

/// How strong is the best unit we can train for this domain?
int CvMilitaryAI::GetPowerOfStrongestBuildableUnit(DomainTypes eDomain)
{
	int iRtnValue = 0;
	for(int iI = 0; iI < GC.getNumUnitInfos(); iI++)
	{
		const UnitTypes eUnit = static_cast<UnitTypes>(iI);
		CvUnitEntry* pkUnitEntry = GC.getUnitInfo(eUnit);
		if(pkUnitEntry != NULL && pkUnitEntry->GetDomainType() == eDomain)
		{
			int iThisPower = pkUnitEntry->GetPower();		// Test the power first, it is much less costly than testing canTrain
			if(iThisPower > iRtnValue)
			{
				if(m_pPlayer->canTrain(eUnit, false /*bContinue*/, false /*bTestVisible*/, true /*bIgnoreCost*/))
				{
					iRtnValue = iThisPower;
				}
			}
		}
	}

	return iRtnValue;
}

/// Log that a strategy is being turned on or off
void CvMilitaryAI::LogStrategy(MilitaryAIStrategyTypes eStrategy, bool bValue)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strTemp;
		CvString playerName;
		CvString strLogName;
		FILogFile* pLog;

		// Open the right file - strategies are logged to the flavor log, not the military one
		playerName = GetPlayer()->getCivilizationShortDescription();
		if(GC.getPlayerAndCityAILogSplit())
		{
			strLogName = "FlavorAILog_" + playerName + ".csv";
		}
		else
		{
			strLogName = "FlavorAILog.csv";
		}
		pLog = LOGFILEMGR.GetLog(strLogName, FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";

		// Strategy Info
		CvMilitaryAIStrategyXMLEntry* pEntry = GC.getMilitaryAIStrategyInfo(eStrategy);
		const char* szType = (pEntry != NULL)? pEntry->GetType() : "INVALID_STRATEGY";

		strTemp.Format("%s, %d", szType, bValue);
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		// Also - write to Other Logs, so that we know what the player is doing in there as well

		if(GC.getPlayerAndCityAILogSplit())
		{
			strLogName = "TechAILog_" + playerName + ".csv";
			pLog = LOGFILEMGR.GetLog(strLogName, FILogFile::kDontTimeStamp);
			pLog->Msg(strOutBuf);

			CvString cityName;

			CvCity* pLoopCity;
			int iLoop;

			for(pLoopCity = GetPlayer()->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = GetPlayer()->nextCity(&iLoop))
			{
				cityName = pLoopCity->getName();
				strLogName= "CityStrategyAILog_" + playerName + "_" + cityName + ".csv";
				pLog = LOGFILEMGR.GetLog(strLogName, FILogFile::kDontTimeStamp);
				pLog->Msg(strOutBuf);
			}
		}
		else
		{
			pLog = LOGFILEMGR.GetLog("CityStrategyAILog.csv", FILogFile::kDontTimeStamp);
			pLog->Msg(strOutBuf);
			pLog = LOGFILEMGR.GetLog("TechAILog.csv", FILogFile::kDontTimeStamp);
			pLog->Msg(strOutBuf);
		}
	}
}

/// Log some military status info each turn
void CvMilitaryAI::LogMilitaryStatus(const SPMilitaryPlan& plan)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strTemp;
		CvString playerName;
		CvCity* pCity;
		CvString cityName;
		FILogFile* pLog;

		// Open the right file
		playerName = GetPlayer()->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		// Very first update (to write header row?)
		if(GC.getGame().getGameTurn() == 1 && m_pPlayer->GetID() == 0)
		{
			strTemp.Format("Turn, Player, Cities, Settlers, Civ Threat, Barb Threat, Land Units, Land In Armies, Rec Land Size, Land Reserve, Naval Units, Naval In Armies, Rec Naval Size, Most Threatened, Danger");
			pLog->Msg(strTemp);
		}

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";

		// City info
		strTemp.Format("%d, %d, ", m_pPlayer->getNumCities(), m_pPlayer->GetNumUnitsWithUnitAI(UNITAI_SETTLE, true));
		strOutBuf = strBaseString + strTemp;

		//Threat Info
		strTemp.Format("%d, %d, ", m_iTotalThreatWeight, GetBarbarianThreatTotal());
		strOutBuf += strTemp;

		// Military size Info
		int iNavalSize = MilitaryAIHelpers::ComputeRecommendedNavySize(m_pPlayer);
		strTemp.Format("%d, %d, %d, %d, %d, %d, %d, ", m_iNumLandUnits, m_iNumLandUnitsInArmies, m_iRecommendedMilitarySize, m_iMandatoryReserveSize, m_iNumNavalUnits, m_iNumNavalUnitsInArmies, iNavalSize);
		strOutBuf += strTemp;

		// One machine-readable row per major AI turn. Keep the existing mixed log intact.
		// Strength is the snapshot used to make decisions, before purchases and disbands.
		if(SP_SMART_WAR_AI_ON && m_pPlayer->isMajorCiv() && !m_pPlayer->isHuman())
		{
			FILogFile* pDecisions = LOGFILEMGR.GetLog("MilitaryDecisions.csv", FILogFile::kDontTimeStamp);
			static bool bHeaderWritten = false;
			if(!bHeaderWritten)
			{
				pDecisions->Msg("turn,player,cities,wars,threat,land,committed,melee,mobile,ranged,aa,reserve,target,land_state,navy,naval_target,naval_state,air,army,strategies,phase,raw_target,fronts,nearby_threat,threatened_cities,opponent_bonus,heavy_losses,falling_back,visible_ranged,visible_mobile,production,net_income,gold,manpower,troop_limit,free_troops,total_troops");
				bHeaderWritten = true;
			}

			CvString strategies;
			for(int i = 0; i < m_pAIStrategies->GetNumMilitaryAIStrategies(); ++i)
			{
				if(m_pabUsingStrategy[i])
				{
					if(!strategies.empty())
						strategies += "|";
					strategies += m_pAIStrategies->GetEntry(i)->GetType();
				}
			}
			pDecisions->Msg("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
				GC.getGame().getGameTurn(), m_pPlayer->GetID(), m_pPlayer->getNumCities(), GetNumberCivsAtWarWith(),
				m_iTotalThreatWeight, m_iNumLandUnits, m_iNumLandUnitsInArmies, m_iNumMeleeLandUnits,
				m_iNumMobileLandUnits, m_iNumRangedLandUnits, m_iNumAntiAirUnits, m_iMandatoryReserveSize,
				m_iRecommendedMilitarySize, m_eLandDefenseState, m_iNumNavalUnits, iNavalSize,
				m_eNavalDefenseState, m_iNumAirUnits, m_eArmyTypeBeingBuilt, strategies.c_str(), plan.Name(), plan.rawTarget,
				plan.fronts, plan.nearbyThreat, plan.threatenedCities, plan.opponentBonus, (int)plan.heavyLosses, (int)plan.fallingBack,
				plan.visibleRanged, plan.visibleMobile, plan.production, plan.income, plan.gold, plan.manpower,
				(int)plan.limitedTroops, plan.freeTroops, plan.totalTroops);
		}

		// Most threatened city
		pCity = GetMostThreatenedCity();
		if(pCity != NULL)
		{
			cityName = pCity->getName();
			strOutBuf += cityName;
			strTemp.Format(", %d", pCity->getThreatValue());
			strOutBuf += strTemp;
		}

		pLog->Msg(strOutBuf);
	}
}

/// Log some military status info each turn
void CvMilitaryAI::LogAvailableForces()
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString playerName;
		CvString strTemp;
		FILogFile* pLog;
		int iCapitalX = 0;
		int iCapitalY = 0;
		CvCity* pCapital = GetPlayer()->getCapitalCity();
		if(pCapital)
		{
			iCapitalX = pCapital->getX();
			iCapitalY = pCapital->getY();
		}

		// Open the right file
		playerName = GetPlayer()->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", ";

		if(m_eArmyTypeBeingBuilt == ARMY_TYPE_LAND)
		{
			strTemp = "Land Army Under Construction";
		}
		else
		{
			strTemp = "Naval Invasion Under Construction";
		}
		strOutBuf = strBaseString + strTemp;
		pLog->Msg(strOutBuf);

		// Loop through our units
		CvUnit* pLoopUnit;
		int iLoop;
		for(pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
		{
			// Never want immobile/dead units, explorers, ones that have already moved or automated human units
			if(pLoopUnit->TurnProcessed() || pLoopUnit->isDelayedDeath() || pLoopUnit->AI_getUnitAIType() == UNITAI_UNKNOWN ||  pLoopUnit->AI_getUnitAIType() == UNITAI_EXPLORE || !pLoopUnit->canMove() || pLoopUnit->isHuman())
			{
				continue;
			}

			// Now down to land and sea units ... in these groups our unit must have a base combat strength ... or be a great general/admiral
			else if(!pLoopUnit->IsCombatUnit() && !(pLoopUnit->IsGreatGeneral() || pLoopUnit->IsGreatAdmiral()))
			{
				continue;
			}

			// No units finishing up operations
			else if(pLoopUnit->GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() >= GC.getGame().getGameTurn())
			{
				continue;
			}

			int iArmyID = pLoopUnit->getArmyID();
			int iDist = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), iCapitalX, iCapitalY);
			strTemp.Format("%s, Damage=%d, ArmyID=%d, X=%d, Y=%d, DistFromCap=%d", pLoopUnit->getName().GetCString(), pLoopUnit->getDamage(), iArmyID, pLoopUnit->getX(), pLoopUnit->getY(), iDist);
			strOutBuf = strBaseString + strTemp;

			pLog->Msg(strOutBuf);
		}
	}
}

/// Log some military status info each turn
void CvMilitaryAI::LogWarStateChange(PlayerTypes ePlayer, WarStateTypes eNewWarState, WarStateTypes eOldWarState)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strTemp;
		CvString playerName;
		CvString opponentName;
		FILogFile* pLog;

		// Open the right file
		playerName = GetPlayer()->getCivilizationShortDescription();
		opponentName = GET_PLAYER(ePlayer).getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += playerName + ", vs. " + opponentName + ", New War State: ";

		// New War State
		switch(eNewWarState)
		{
		case WAR_STATE_CALM:
			strTemp.Format("Calm");
			break;
		case WAR_STATE_NEARLY_WON:
			strTemp.Format("Nearly Won");
			break;
		case WAR_STATE_OFFENSIVE:
			strTemp.Format("Offensive");
			break;
		case WAR_STATE_STALEMATE:
			strTemp.Format("Stalemate");
			break;
		case WAR_STATE_DEFENSIVE:
			strTemp.Format("Defensive");
			break;
		case WAR_STATE_NEARLY_DEFEATED:
			strTemp.Format("Nearly Defeated");
			break;
		default:
			strTemp.Format("XXX");
			break;
		}
		strOutBuf = strBaseString + strTemp + ", Old War State: ";

		// Old War State
		switch(eOldWarState)
		{
		case WAR_STATE_CALM:
			strTemp.Format("Calm");
			break;
		case WAR_STATE_NEARLY_WON:
			strTemp.Format("Nearly Won");
			break;
		case WAR_STATE_OFFENSIVE:
			strTemp.Format("Offensive");
			break;
		case WAR_STATE_STALEMATE:
			strTemp.Format("Stalemate");
			break;
		case WAR_STATE_DEFENSIVE:
			strTemp.Format("Defensive");
			break;
		case WAR_STATE_NEARLY_DEFEATED:
			strTemp.Format("Nearly Defeated");
			break;
		default:
			strTemp.Format("XXX");
			break;
		}
		strOutBuf += strTemp;
		pLog->Msg(strOutBuf);
	}
}

/// Log that a unit is being scrapped
void CvMilitaryAI::LogScrapUnit(UnitHandle pUnit, bool bDeficit, bool bConquest)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strTemp;
		CvString playerName;
		FILogFile* pLog;

		// Open the right file
		playerName = m_pPlayer->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(playerName), FILogFile::kDontTimeStamp);

		strOutBuf.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strOutBuf += playerName + ", ";

		strTemp.Format("Scrapping %s, X: %d, Y: %d, ", pUnit->getUnitInfo().GetDescription(), pUnit->getX(), pUnit->getY());
		strOutBuf += strTemp;
		if(bDeficit)
		{
			strOutBuf += "IN DEFICIT, ";
		}
		else
		{
			strOutBuf += "Finances ok, ";
		}
		if(bConquest)
		{
			strOutBuf += "CONQUEST, ";
		}
		else
		{
			strOutBuf += "Other GS, ";
		}
		if(pUnit->getDomainType() == DOMAIN_LAND)
		{
			strTemp.Format("Num Land Units: %d, In Armies %d, Rec Size: %d, ", m_iNumLandUnits, m_iNumLandUnitsInArmies, m_iRecommendedMilitarySize);
		}
		else
		{
			strTemp.Format("Num Naval Units: %d, In Armies %d, ", m_iNumNavalUnits, m_iNumNavalUnitsInArmies);
		}
		strOutBuf += strTemp;
		pLog->Msg(strOutBuf);
	}
}

/// Log a message to the high-level summary log
void CvMilitaryAI::LogMilitarySummaryMessage(const CvString& strMsg)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strPlayerName = m_pPlayer->getCivilizationShortDescription();
		FILogFile* pLog = LOGFILEMGR.GetLog(GetLogFileName(strPlayerName, true/*bSummary*/), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += strPlayerName + ", ";
		strOutBuf = strBaseString + strMsg;
		pLog->Msg(strOutBuf);
	}
}

/// Build log filename
CvString CvMilitaryAI::GetLogFileName(CvString& playerName, bool bSummary) const
{
	CvString strLogName;

	if (bSummary)
	{
		strLogName = "MilitarySummary.csv";
	}
	else
	{
		if(GC.getPlayerAndCityAILogSplit())
		{
			strLogName = "MilitaryAILog_" + playerName + ".csv";
		}
		else
		{
			strLogName = "MilitaryAILog.csv";
		}
	}

	return strLogName;
}

// NON-MEMBER FUNCTIONS
//
// These are functions that do not need access to the internals of the CvMilitaryAI class.
// Keep them as non-member functions to:
// a) simplify the class (improving encapsulation, reducing coupling)
// b) allow their general use by other classes

// Figure out what the WeightThreshold Mod should be by looking at the Flavors for this player & the Strategy
int MilitaryAIHelpers::GetWeightThresholdModifier(MilitaryAIStrategyTypes eStrategy, CvPlayer* pPlayer)
{
	int iWeightThresholdModifier = 0;

	CvMilitaryAIStrategyXMLEntries* pkAIStrategies = pPlayer->GetMilitaryAI()->GetMilitaryAIStrategies();
	CvFlavorManager* pkFlavorManager = pPlayer->GetFlavorManager();
	// Look at all Flavors for the Player & this Strategy
	for(int iFlavorLoop = 0; iFlavorLoop < GC.getNumFlavorTypes(); iFlavorLoop++)
	{
		FlavorTypes eFlavor = (FlavorTypes) iFlavorLoop;
		int iPersonalityFlavor = pkFlavorManager->GetPersonalityIndividualFlavor(eFlavor);
		CvMilitaryAIStrategyXMLEntry* pkEntry = pkAIStrategies->GetEntry(eStrategy);
		CvAssert(pkEntry != NULL);
		if(pkEntry)
		{
			int iStrategyFlavorMod = pkEntry->GetPersonalityFlavorThresholdMod(eFlavor);

			iWeightThresholdModifier += (iPersonalityFlavor * iStrategyFlavorMod);
		}
	}

	return iWeightThresholdModifier;
}

/// "Enough Military Units" Player Strategy: Does this player have too many military units?  If so, adjust flavors
bool MilitaryAIHelpers::IsTestStrategy_EnoughMilitaryUnits(CvPlayer* pPlayer)
{
	// Are we running at a deficit?
	EconomicAIStrategyTypes eStrategyLosingMoney = (EconomicAIStrategyTypes) GC.getInfoTypeForString("ECONOMICAISTRATEGY_LOSING_MONEY");
	bool bInDeficit = pPlayer->GetEconomicAI()->IsUsingStrategy(eStrategyLosingMoney);

	// Are we running anything other than the Conquest Grand Strategy?
	AIGrandStrategyTypes eConquestGrandStrategy = (AIGrandStrategyTypes) GC.getInfoTypeForString("AIGRANDSTRATEGY_CONQUEST");
	if(eConquestGrandStrategy != NO_AIGRANDSTRATEGY)
	{
		if(bInDeficit || pPlayer->GetGrandStrategyAI()->GetActiveGrandStrategy() != eConquestGrandStrategy || pPlayer->GetMilitaryAI()->GetPercentOfRecommendedMilitarySize() > 125)
		{
			if(pPlayer->GetMilitaryAI()->GetLandDefenseState() == DEFENSE_STATE_ENOUGH)
			{
				return true;
			}
		}
		else
		{
			return false;
		}
	}

	return false;
}

/// "Empire Defense" Player Strategy: Adjusts military flavors if the player doesn't have the recommended number of units
bool MilitaryAIHelpers::IsTestStrategy_EmpireDefense(CvPlayer* pPlayer)
{
	if(pPlayer->GetMilitaryAI()->GetLandDefenseState() == DEFENSE_STATE_NEEDED)
	{
		return true;
	}

	return false;
}

/// "Empire Defense" Player Strategy: If we have less than 1 unit per city (tweaked a bit by threat level), we NEED some units
bool MilitaryAIHelpers::IsTestStrategy_EmpireDefenseCritical(CvPlayer* pPlayer)
{
	if(pPlayer->GetMilitaryAI()->GetLandDefenseState() == DEFENSE_STATE_CRITICAL)
	{
		return true;
	}

	return false;
}

/// "Enough Naval Units" Strategy: build navies
bool MilitaryAIHelpers::IsTestStrategy_EnoughNavalUnits(CvPlayer* pPlayer)
{
	if(pPlayer->GetMilitaryAI()->GetNavalDefenseState() == DEFENSE_STATE_ENOUGH)
	{
		return true;
	}

	return false;
}

/// "Need Naval Units" Strategy: build navies
bool MilitaryAIHelpers::IsTestStrategy_NeedNavalUnits(CvPlayer* pPlayer)
{
	if(pPlayer->GetMilitaryAI()->GetNavalDefenseState() == DEFENSE_STATE_NEEDED)
	{
		return true;
	}

	return false;
}

/// "Need Naval Units Critical" Strategy: build navies NOW
bool MilitaryAIHelpers::IsTestStrategy_NeedNavalUnitsCritical(CvPlayer* pPlayer)
{
	if(pPlayer->GetMilitaryAI()->GetNavalDefenseState() == DEFENSE_STATE_CRITICAL)
	{
		return true;
	}

	return false;
}

/// "War Mobilization" Player Strategy: Does this player want to mobilize for war?  If so, adjust flavors
bool MilitaryAIHelpers::IsTestStrategy_WarMobilization(MilitaryAIStrategyTypes eStrategy, CvPlayer* pPlayer)
{
	int iCurrentWeight = 0;
	PlayerTypes eOtherPlayer;

	// If we're at war don't bother with this Strategy
	MilitaryAIStrategyTypes eStrategyAtWar = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_AT_WAR");

	if(eStrategyAtWar != NO_MILITARYAISTRATEGY)
	{
		if(pPlayer->GetMilitaryAI()->IsUsingStrategy(eStrategyAtWar))
		{
			return false;
		}
	}

	// Are we running the Conquest Grand Strategy?
	AIGrandStrategyTypes eConquestGrandStrategy = (AIGrandStrategyTypes) GC.getInfoTypeForString("AIGRANDSTRATEGY_CONQUEST");
	if(eConquestGrandStrategy != NO_AIGRANDSTRATEGY)
	{
		if(pPlayer->GetGrandStrategyAI()->GetActiveGrandStrategy() == eConquestGrandStrategy)
		{
			iCurrentWeight += 25;
		}
	}

	CvDiplomacyAI* pkDiplomacyAI = pPlayer->GetDiplomacyAI();
	for(int iMajorLoop = 0; iMajorLoop < MAX_MAJOR_CIVS; iMajorLoop++)
	{
		eOtherPlayer = (PlayerTypes) iMajorLoop;

		// Mobilize for war is automatic if we are preparing a sneak attack
		if(pkDiplomacyAI->GetWarGoal(eOtherPlayer) == WAR_GOAL_PREPARE || pPlayer->GetMilitaryAI()->GetArmyBeingBuilt() != NO_ARMY_TYPE)
		{
			iCurrentWeight += 100;
		}

		// Add in weight for each civ we're on really bad terms with
		else if(pkDiplomacyAI->GetMajorCivApproach(eOtherPlayer, /*bHideTrueFeelings*/ false) == MAJOR_CIV_APPROACH_WAR ||
		        pkDiplomacyAI->GetMajorCivApproach(eOtherPlayer, /*bHideTrueFeelings*/ false) == MAJOR_CIV_APPROACH_HOSTILE ||
		        pkDiplomacyAI->GetMajorCivApproach(eOtherPlayer, /*bHideTrueFeelings*/ false) == MAJOR_CIV_APPROACH_AFRAID)
		{
			iCurrentWeight += 50;
		}

		// And some if on fairly bad terms
		// Add in weight for each civ we're on really bad terms with
		else if(pkDiplomacyAI->GetMajorCivApproach(eOtherPlayer, /*bHideTrueFeelings*/ false) == MAJOR_CIV_APPROACH_GUARDED ||
		        pkDiplomacyAI->GetMajorCivApproach(eOtherPlayer, /*bHideTrueFeelings*/ false) == MAJOR_CIV_APPROACH_DECEPTIVE)
		{
			iCurrentWeight += 25;
		}
	}

	CvMilitaryAIStrategyXMLEntry* pStrategy = pPlayer->GetMilitaryAI()->GetMilitaryAIStrategies()->GetEntry(eStrategy);
	CvAssert(pStrategy != NULL);
	if(pStrategy)
	{
		int iWeightThreshold = pStrategy->GetWeightThreshold();	// 100
		if(iCurrentWeight >= iWeightThreshold)
		{
			return true;
		}
	}

	return false;
}

/// "At War" Player Strategy: If the player is at war, increase OFFENSE, DEFENSE and MILITARY_TRAINING.  Then look into which operation(s) to run
bool MilitaryAIHelpers::IsTestStrategy_AtWar(CvPlayer* pPlayer)
{
	return (pPlayer->GetMilitaryAI()->GetNumberCivsAtWarWith() > 0);
}

/// "Minor Civ GeneralDefense" Player Strategy: Prioritize CITY_DEFENSE and DEFENSE
bool MilitaryAIHelpers::IsTestStrategy_MinorCivGeneralDefense()
{
	return true;
}

/// "Minor Civ Threat Elevated" Player Strategy: If a Minor Civ is in danger, turn CITY_DEFENSE and DEFENSE up
bool MilitaryAIHelpers::IsTestStrategy_MinorCivThreatElevated(CvPlayer* pPlayer)
{
	if(pPlayer->GetMinorCivAI()->GetStatus() == MINOR_CIV_STATUS_ELEVATED)
	{
		return true;
	}

	return false;
}

/// "Minor Civ Threat Critical" Player Strategy: If a Minor Civ is in danger, turn CITY_DEFENSE and DEFENSE up
bool MilitaryAIHelpers::IsTestStrategy_MinorCivThreatCritical(CvPlayer* pPlayer)
{
	if(pPlayer->GetMinorCivAI()->GetStatus() == MINOR_CIV_STATUS_CRITICAL)
	{
		return true;
	}

	return false;
}

/// "Eradicate Barbarians" Player Strategy: If there is a large group of barbarians units or camps near our civilization, increase OFFENSE
bool MilitaryAIHelpers::IsTestStrategy_EradicateBarbarians(MilitaryAIStrategyTypes eStrategy, CvPlayer* pPlayer, int iBarbarianCampCount, int iVisibleBarbarianCount)
{
	int iStrategyWeight;
	PlayerTypes eOtherPlayer;

	// If we're at war don't bother with this Strategy (unless it is clear we are already winning)
	MilitaryAIStrategyTypes eStrategyAtWar = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_AT_WAR");
	if(eStrategyAtWar != NO_MILITARYAISTRATEGY)
	{
		if(pPlayer->GetMilitaryAI()->IsUsingStrategy(eStrategyAtWar))
		{
			if(!pPlayer->GetDiplomacyAI()->GetStateAllWars() == STATE_ALL_WARS_WINNING)
			{
				return false;
			}
		}
	}

	// We ARE getting our guys back
	CvPlayerAI& BarbPlayer = GET_PLAYER(BARBARIAN_PLAYER);
	CvUnit* pLoopUnit = NULL;
	int iLoop;
	for (pLoopUnit = BarbPlayer.firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = BarbPlayer.nextUnit(&iLoop))
	{
		if (pLoopUnit->GetOriginalOwner() == pPlayer->GetID() && (pLoopUnit->AI_getUnitAIType() == UNITAI_SETTLE || pLoopUnit->AI_getUnitAIType() == UNITAI_WORKER))
		{
			return true;
		}
	}

	CvMilitaryAIStrategyXMLEntry* pStrategy = pPlayer->GetMilitaryAI()->GetMilitaryAIStrategies()->GetEntry(eStrategy);
	CvAssert(pStrategy != NULL);
	if(pStrategy)
	{
		iStrategyWeight = iBarbarianCampCount * 50 + iVisibleBarbarianCount * 25;   // Two visible camps or 3 roving Barbarians will trigger this
		int iWeightThresholdModifier = GetWeightThresholdModifier(eStrategy, pPlayer);
		int iWeightThreshold = pStrategy->GetWeightThreshold() + iWeightThresholdModifier;

		if(iStrategyWeight >= iWeightThreshold * 2 && iVisibleBarbarianCount > 0) // barbs are a big threat, our sneak attack plan can wait
		{
			return true;
		}
		else if(iStrategyWeight >= iWeightThreshold)
		{
			// Also don't bother if we're building up for a sneak attack
			CvDiplomacyAI* pkDiplomacyAI = pPlayer->GetDiplomacyAI();
			for(int iMajorLoop = 0; iMajorLoop < MAX_MAJOR_CIVS; iMajorLoop++)
			{
				eOtherPlayer = (PlayerTypes) iMajorLoop;
				if(pkDiplomacyAI->GetWarGoal(eOtherPlayer) == WAR_GOAL_PREPARE)
				{
					return false;
				}
			}

			return true;
		}
		// If we have an operation of this type running, we don't want to turn this strategy off
		else if(pPlayer->haveAIOperationOfType(AI_OPERATION_DESTROY_BARBARIAN_CAMP))
		{
			return true;
		}
	}

	return false;
}

/// "Winning Wars" Strategy: boost OFFENSE over DEFENSE
bool MilitaryAIHelpers::IsTestStrategy_WinningWars(CvPlayer* pPlayer)
{
	if(pPlayer->GetDiplomacyAI()->GetStateAllWars() == STATE_ALL_WARS_WINNING)
	{
		return true;
	}
	return false;
}

/// "Losing Wars" Strategy: boost DEFENSE over OFFENSE
bool MilitaryAIHelpers::IsTestStrategy_LosingWars(CvPlayer* pPlayer)
{
	if(pPlayer->GetDiplomacyAI()->GetStateAllWars() == STATE_ALL_WARS_LOSING)
	{
		return true;
	}
	return false;
}

/// "Enough Ranged" Player Strategy: If a player has too many ranged units
bool MilitaryAIHelpers::IsTestStrategy_EnoughRangedUnits(CvPlayer* pPlayer, int iNumRanged, int iNumMelee)
{
	int iFlavorRange = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_RANGED"));
	int iRatio = iNumRanged * 10 / max(1,iNumMelee+iNumRanged);
	return (iRatio >= iFlavorRange);
}

/// "Need Ranged" Player Strategy: If a player has too many melee units
bool MilitaryAIHelpers::IsTestStrategy_NeedRangedUnits(CvPlayer* pPlayer, int iNumRanged, int iNumMelee)
{
	int iFlavorRange = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_RANGED"));
	int iRatio = iNumRanged * 10 / max(1,iNumMelee+iNumRanged);
	return (iRatio <= iFlavorRange / 2);
}

/// "Need Ranged Early" Player Strategy: If a player is planning a early sneak attack we need to make sure that ranged are built since this will block this
bool MilitaryAIHelpers::IsTestStrategy_NeedRangedDueToEarlySneakAttack(CvPlayer* pPlayer)
{
	MilitaryAIStrategyTypes eStrategyWarMob = (MilitaryAIStrategyTypes) GC.getInfoTypeForString("MILITARYAISTRATEGY_WAR_MOBILIZATION");
	if(eStrategyWarMob != NO_MILITARYAISTRATEGY)
	{
		if(pPlayer->GetMilitaryAI()->IsUsingStrategy(eStrategyWarMob))
		{
			return true;
		}
	}
	return false;
}

/// "Enough Mobile" Player Strategy: If a player has too many mobile units
bool MilitaryAIHelpers::IsTestStrategy_EnoughMobileUnits(CvPlayer* pPlayer, int iNumMobile, int iNumMelee)
{
	int iFlavorMobile = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_MOBILE"));
	int iRatio = iNumMobile * 10 / max(1,iNumMelee+iNumMobile);
	return (iRatio >= iFlavorMobile);
}

/// "Need Mobile" Player Strategy: If a player has too many slow units
bool MilitaryAIHelpers::IsTestStrategy_NeedMobileUnits(CvPlayer* pPlayer, int iNumMobile, int iNumMelee)
{
	int iFlavorMobile = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_MOBILE"));
	int iRatio = iNumMobile * 10 / max(1,iNumMelee+iNumMobile);
	return (iRatio <= iFlavorMobile / 2);
}

/// "Enough Air" Player Strategy: If a player has too many air units
bool MilitaryAIHelpers::IsTestStrategy_EnoughAirUnits(CvPlayer* pPlayer, int iNumAir, int iNumMelee)
{
	int iFlavorAir = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_AIR"));
	int iRatio = iNumAir * 10 / max(1,iNumMelee+iNumAir);
	return (iRatio >= iFlavorAir);
}

/// "Need Air" Player Strategy: If a player has too few flying units
bool MilitaryAIHelpers::IsTestStrategy_NeedAirUnits(CvPlayer* pPlayer, int iNumAir, int iNumMelee)
{
	int iFlavorAir = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_AIR"));
	int iRatio = iNumAir * 10 / max(1,iNumMelee+iNumAir);
	return (iRatio <= iFlavorAir / 2);
}

/// "Need A Nuke" Player Strategy: If a player has no nukes but he could
bool MilitaryAIHelpers::IsTestStrategy_NeedANuke(CvPlayer* pPlayer)
{
	if(GC.getGame().isNoNukes())
	{
		return false;
	}

	int iFlavorNuke = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_NUKE"));
	int iNumNukes = pPlayer->getNumNukeUnits();

	return (iNumNukes < iFlavorNuke / 3);
}

/// "Enough Anti-Air" Player Strategy: If a player has too many AA units
bool MilitaryAIHelpers::IsTestStrategy_EnoughAntiAirUnits(CvPlayer* pPlayer, int iNumAA, int iNumMelee)
{
	bool bAnyAirforce = false;
	PlayerTypes eLoopPlayer;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		eLoopPlayer = (PlayerTypes) iPlayerLoop;
		if(eLoopPlayer != pPlayer->GetID() && pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer))
		{
			if(GET_PLAYER(eLoopPlayer).GetMilitaryAI()->HasAirforce())
			{
				bAnyAirforce = true;
				break;
			}
		}
	}

	if(bAnyAirforce)
	{
#if defined(MOD_CONFIG_AI_IN_XML)
		// The original code simplifies to 4*iNumAA > iNumMelee
		return (GD_INT_GET(AI_CONFIG_MILITARY_MELEE_PER_AA)*iNumAA > iNumMelee);
#else
		int iRatio = (iNumAA * 10) / max(1,iNumMelee+iNumAA);
		return (iRatio > 2);
#endif
	}
	else
	{
		return true;
	}
}

/// "Need Anti-Air" Player Strategy: If a player has too many AA units
bool MilitaryAIHelpers::IsTestStrategy_NeedAntiAirUnits(CvPlayer* pPlayer, int iNumAA, int iNumMelee)
{
	bool bAnyAirforce = false;
	PlayerTypes eLoopPlayer;
	for(int iPlayerLoop = 0; iPlayerLoop < MAX_MAJOR_CIVS; iPlayerLoop++)
	{
		eLoopPlayer = (PlayerTypes) iPlayerLoop;
		if(eLoopPlayer != pPlayer->GetID() && pPlayer->GetDiplomacyAI()->IsPlayerValid(eLoopPlayer))
		{
			if(GET_PLAYER(eLoopPlayer).GetMilitaryAI()->HasAirforce())
			{
				bAnyAirforce = true;
				break;
			}
		}
	}

	if(bAnyAirforce)
	{
#if defined(MOD_CONFIG_AI_IN_XML)
		// This original code simplifies to 4*iNumAA <= iNumMelee
		return (GD_INT_GET(AI_CONFIG_MILITARY_MELEE_PER_AA)*iNumAA <= iNumMelee);
#else
		int iRatio = (iNumAA * 10) / max(1,iNumMelee+iNumAA);
		return (iRatio <= 2);
#endif
	}
	else
	{
		return false;
	}
}

/// "Need Air Carrier" Player Strategy: If a player needs some aircraft carriers
bool MilitaryAIHelpers::IsTestStrategy_NeedAirCarriers(CvPlayer* pPlayer)
{
	int iNumLoadableAirUnits = 0;
	int iNumTotalCargoSpace = 0;
#if defined(MOD_AI_SMART_V3)
	int iNumCargoUnits = 0;
	int iNumNavalUnits = 0;
#endif
	CvUnit* pLoopUnit;
	int iLoop;
	SpecialUnitTypes eSpecialUnitPlane = (SpecialUnitTypes) GC.getInfoTypeForString("SPECIALUNIT_FIGHTER");
	for(pLoopUnit = pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = pPlayer->nextUnit(&iLoop))
	{
		// Don't count civilians or exploration units
		if(pLoopUnit->AI_getUnitAIType() != UNITAI_EXPLORE && pLoopUnit->AI_getUnitAIType() != UNITAI_EXPLORE_SEA)
		{
#if defined(MOD_AI_SMART_V3)
			if(pLoopUnit->getDomainType() == DOMAIN_SEA)
			{
				iNumNavalUnits++;
			}
#endif
			if(pLoopUnit->cargoSpace() > 0)
			{
				if(pLoopUnit->specialCargo() != NO_SPECIALUNIT)
				{
					if(pLoopUnit->specialCargo() != eSpecialUnitPlane)
					{
						continue;
					}
				}

				if (pLoopUnit->domainCargo() != NO_DOMAIN)
				{
					if (pLoopUnit->domainCargo() != DOMAIN_AIR)
					{
						continue;
					}
				}
#if defined(MOD_AI_SMART_V3)
				iNumCargoUnits++;
#endif
				iNumTotalCargoSpace += pLoopUnit->cargoSpace();
			}
			else if (pLoopUnit->getSpecialUnitType() == eSpecialUnitPlane)
			{
				iNumLoadableAirUnits += 1;
			}
		}
	}

	int iFactor = 1;
#if defined(MOD_CONFIG_AI_IN_XML)
	// Why would we ever want to load EVERY plane onto a carrier?
	iFactor = GC.getAI_CONFIG_MILITARY_AIRCRAFT_PER_CARRIER_SPACE();
#endif
	if ((iNumLoadableAirUnits > iFactor*iNumTotalCargoSpace) || (MOD_SP_SMART_AI && (iNumNavalUnits / 6) >= iNumCargoUnits))
	{
		return true;
	}
	else
	{
		return false;
	}
}

// MORE NON-MEMBER FUNCTIONS

///	How many military units should we have given current threats?
int MilitaryAIHelpers::ComputeRecommendedNavySize(CvPlayer* pPlayer)
{
	int iNumUnitsWanted = 0;
	int iFlavorNaval = pPlayer->GetGrandStrategyAI()->GetPersonalityAndGrandStrategy((FlavorTypes)GC.getInfoTypeForString("FLAVOR_NAVAL"));
	// cap at 10?

	double dMultiplier;

	// Start with 1
	iNumUnitsWanted = 1;

	int iNumCoastalCities = 0;
	int iLoop;
	CvCity* pCity;
	for(pCity = pPlayer->firstCity(&iLoop); pCity != NULL; pCity = pPlayer->nextCity(&iLoop))
	{
		if(pCity->isCoastal(-1))
		{
			iNumCoastalCities++;
		}
	}

	iNumUnitsWanted += iNumCoastalCities;
	// Scale up or down based on true threat level and a bit by flavors (multiplier should range from about 0.75 to 2.0)
	dMultiplier = (double)0.75 + ((double)pPlayer->GetMilitaryAI()->GetHighestThreat() / (double)4.0) + ((double)(iFlavorNaval) / (double)40.0);
	iNumUnitsWanted = (int)((double)iNumUnitsWanted * dMultiplier* /*0.67*/ GC.getAI_STRATEGY_NAVAL_UNITS_PER_CITY());

	iNumUnitsWanted = max(1,iNumUnitsWanted);

	EconomicAIStrategyTypes eStrategyNavalMap = (EconomicAIStrategyTypes) GC.getInfoTypeForString("ECONOMICAISTRATEGY_NAVAL_MAP");
	EconomicAIStrategyTypes eExpandOtherContinents = (EconomicAIStrategyTypes) GC.getInfoTypeForString("ECONOMICAISTRATEGY_EXPAND_TO_OTHER_CONTINENTS");
	if (pPlayer->GetEconomicAI()->IsUsingStrategy(eStrategyNavalMap) || pPlayer->GetEconomicAI()->IsUsingStrategy(eExpandOtherContinents))
	{
		iNumUnitsWanted *= 3;
		iNumUnitsWanted /= 2;
	}

	if (pPlayer->getCivilizationInfo().isCoastalCiv())
	{
		iNumUnitsWanted *= 3;
		iNumUnitsWanted /= 2;
	}

	// if we are going for conquest we want at least one more task force
	int iGT = GC.getGame().getGameTurn();
	iGT = min(iGT,200);
	AIGrandStrategyTypes eConquestGrandStrategy = (AIGrandStrategyTypes) GC.getInfoTypeForString("AIGRANDSTRATEGY_CONQUEST");
	if(eConquestGrandStrategy != NO_AIGRANDSTRATEGY)
	{
		if(pPlayer->GetGrandStrategyAI()->GetActiveGrandStrategy() == eConquestGrandStrategy)
		{
			iNumUnitsWanted += (10 * iGT) / 200;
		}
	}

	return iNumUnitsWanted;
}

/// How many slots in this army can we fill right now with available units?
int MilitaryAIHelpers::NumberOfFillableSlots(CvPlayer* pPlayer, MultiunitFormationTypes formation, bool bRequiresNavalMoves, int* piNumberSlotsRequired, int* piNumberLandReservesUsed)
{
	CvUnit* pLoopUnit;
	int iLoop;
	FStaticVector< CvFormationSlotEntry, 10, false, c_eCiv5GameplayDLL > slotsToFill;
	FStaticVector< CvFormationSlotEntry, 10, false, c_eCiv5GameplayDLL >::iterator it;
	int iWillBeFilled = 0;
	int iLandReservesUsed = 0;

	CvMultiUnitFormationInfo* thisFormation = GC.getMultiUnitFormationInfo(formation);
	for(int iThisSlotIndex = 0; iThisSlotIndex < thisFormation->getNumFormationSlotEntries(); iThisSlotIndex++)
	{
		const CvFormationSlotEntry& thisSlotEntry = thisFormation->getFormationSlotEntry(iThisSlotIndex);
		slotsToFill.push_back(thisSlotEntry);
	}

	bool bMustBeDeepWaterNaval = GET_TEAM(pPlayer->getTeam()).canEmbarkAllWaterPassage() && thisFormation->IsRequiresNavalUnitConsistency();

	for(pLoopUnit = pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = pPlayer->nextUnit(&iLoop))
	{
		// Don't count scouts
		if(pLoopUnit->AI_getUnitAIType() != UNITAI_EXPLORE && pLoopUnit->AI_getUnitAIType() != UNITAI_EXPLORE_SEA)
		{
			// Don't count units that are damaged too heavily
			if(pLoopUnit->GetCurrHitPoints() >= pLoopUnit->GetMaxHitPoints() * GC.getAI_OPERATIONAL_PERCENT_HEALTH_FOR_OPERATION() / 100)
			{
				if(pLoopUnit->getArmyID() == FFreeList::INVALID_INDEX && pLoopUnit->canRecruitFromTacticalAI())
				{
					if(pLoopUnit->GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() < GC.getGame().getGameTurn())
					{
						if(!bRequiresNavalMoves || pLoopUnit->getDomainType() == DOMAIN_SEA || pLoopUnit->CanEverEmbark())
						{
							if (!bMustBeDeepWaterNaval || pLoopUnit->getDomainType() != DOMAIN_SEA || !pLoopUnit->isTerrainImpassable(TERRAIN_OCEAN))
							{
								for(it = slotsToFill.begin(); it != slotsToFill.end(); it++)
								{
									CvFormationSlotEntry slotEntry = *it;
									CvUnitEntry& kUnitInfo = pLoopUnit->getUnitInfo();
									if(kUnitInfo.GetUnitAIType((UnitAITypes)slotEntry.m_primaryUnitType) ||
										kUnitInfo.GetUnitAIType((UnitAITypes)slotEntry.m_secondaryUnitType))
									{
										slotsToFill.erase(it);
										iWillBeFilled++;

										if(pLoopUnit->getDomainType() == DOMAIN_LAND)
										{
											iLandReservesUsed++;
										}
										break;
									}
								}
							}
						}
					}
				}
			}
		}
	}

	// Now go back through remaining slots and see how many were required, we'll need that many more units
	if(piNumberSlotsRequired != NULL)
	{
		(*piNumberSlotsRequired) = iWillBeFilled;
		for(int iThisSlotIndex = 0; iThisSlotIndex < (int)slotsToFill.size(); iThisSlotIndex++)
		{
			if(slotsToFill[iThisSlotIndex].m_requiredSlot)
			{
				(*piNumberSlotsRequired)++;
			}
		}
	}

	if(piNumberLandReservesUsed != NULL)
	{
		*piNumberLandReservesUsed = iLandReservesUsed;
	}
	return iWillBeFilled;
}

/// Army needs more units, which should we build next?
UnitAITypes MilitaryAIHelpers::FirstSlotCityCanFill(CvPlayer* pPlayer, MultiunitFormationTypes formation, bool bRequiresNavalMoves, bool bAtCoastalCity, bool bSecondaryUnit)
{
	CvUnit* pLoopUnit;
	int iLoop;
	FStaticVector< CvFormationSlotEntry, 10, false, c_eCiv5GameplayDLL > slotsToFill;
	FStaticVector< CvFormationSlotEntry, 10, false, c_eCiv5GameplayDLL >::iterator it;

	CvMultiUnitFormationInfo* thisFormation = GC.getMultiUnitFormationInfo(formation);
	for(int iThisSlotIndex = 0; iThisSlotIndex < thisFormation->getNumFormationSlotEntries(); iThisSlotIndex++)
	{
		const CvFormationSlotEntry& thisSlotEntry = thisFormation->getFormationSlotEntry(iThisSlotIndex);
		slotsToFill.push_back(thisSlotEntry);
	}

	bool bMustBeDeepWaterNaval = GET_TEAM(pPlayer->getTeam()).canEmbarkAllWaterPassage() && thisFormation->IsRequiresNavalUnitConsistency();

	for(pLoopUnit = pPlayer->firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = pPlayer->nextUnit(&iLoop))
	{
		// Don't count scouts
		if(pLoopUnit->AI_getUnitAIType() != UNITAI_EXPLORE && pLoopUnit->AI_getUnitAIType() != UNITAI_EXPLORE_SEA)
		{
			// Don't count units that are damaged too heavily
			if(pLoopUnit->GetCurrHitPoints() >= pLoopUnit->GetMaxHitPoints() * GC.getAI_OPERATIONAL_PERCENT_HEALTH_FOR_OPERATION() / 100)
			{
				if(pLoopUnit->getArmyID() == FFreeList::INVALID_INDEX && pLoopUnit->canRecruitFromTacticalAI())
				{
					if(pLoopUnit->GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() < GC.getGame().getGameTurn())
					{
						if(!bRequiresNavalMoves || pLoopUnit->getDomainType() == DOMAIN_SEA || pLoopUnit->CanEverEmbark())
						{
							if (!bMustBeDeepWaterNaval || pLoopUnit->getDomainType() != DOMAIN_SEA || !pLoopUnit->isTerrainImpassable(TERRAIN_OCEAN))
							{
								for(it = slotsToFill.begin(); it != slotsToFill.end(); it++)
								{
									CvFormationSlotEntry slotEntry = *it;
									CvUnitEntry& kUnitInfo = pLoopUnit->getUnitInfo();
									if(kUnitInfo.GetUnitAIType((UnitAITypes)slotEntry.m_primaryUnitType) ||
										kUnitInfo.GetUnitAIType((UnitAITypes)slotEntry.m_secondaryUnitType))
									{
										slotsToFill.erase(it);
										break;
									}
								}
							}
						}
					}
				}
			}
		}
	}

	// If coastal city, try to find the first one that is a naval AI type
	if(bAtCoastalCity)
	{
		for(int iThisSlotIndex = 0; iThisSlotIndex < (int)slotsToFill.size(); iThisSlotIndex++)
		{
			if(slotsToFill[iThisSlotIndex].m_requiredSlot)
			{
				UnitAITypes eType = (UnitAITypes)slotsToFill[iThisSlotIndex].m_primaryUnitType;
				if(eType == UNITAI_ASSAULT_SEA || eType == UNITAI_ATTACK_SEA || eType == UNITAI_RESERVE_SEA || eType == UNITAI_ESCORT_SEA)
				{
					if(!bSecondaryUnit)
					{
						return (UnitAITypes)slotsToFill[iThisSlotIndex].m_primaryUnitType;
					}
					else
					{
						return (UnitAITypes)slotsToFill[iThisSlotIndex].m_secondaryUnitType;
					}
				}
			}
		}
	}

	// Now go back through remaining slots and find first required one
	for(int iThisSlotIndex = 0; iThisSlotIndex < (int)slotsToFill.size(); iThisSlotIndex++)
	{
		if(slotsToFill[iThisSlotIndex].m_requiredSlot)
		{
			if(!bSecondaryUnit)
			{
				return (UnitAITypes)slotsToFill[iThisSlotIndex].m_primaryUnitType;
			}
			else
			{
				return (UnitAITypes)slotsToFill[iThisSlotIndex].m_secondaryUnitType;
			}
		}
	}

	return NO_UNITAI;
}
