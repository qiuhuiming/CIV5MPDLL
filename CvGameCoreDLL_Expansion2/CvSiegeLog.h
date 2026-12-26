#pragma once
#ifndef CIV5_SIEGE_LOG_H
#define CIV5_SIEGE_LOG_H

// A record of sieges for measuring. It only writes: no game state is read back from it and none is kept
namespace CvSiegeLog
{
	enum Who
	{
		WHO_TRIBE,			// a king's campaign; iArmy = the tribe (iKing)
		WHO_OPERATION,		// an AI operation against a king's city (StartBarbarianSiege); iArmy = the operation's id
		WHO_SMART,			// a siege the Smart AI's tactics keep a record of (SPSiegeHistory); iArmy = the city's plot index
		WHO_ARMY,			// a civilization's field army; iArmy = CvCivArmy::iID
	};

	bool IsOn();
	/// An army sets out for a city, or turns to the next one
	void Begin(Who eWho, PlayerTypes eAttacker, int iArmy, const CvCity& kCity, int iStrategy, int iUnits, int iStrength);
	/// It begins to attack: the first turn in which it shoots or strikes at the city
	void Attack(Who eWho, PlayerTypes eAttacker, int iArmy, const CvCity& kCity, int iUnits, int iStrength);
	/// It is over. The city may be gone, so the caller gives what it still knows. iReason: the caller's own number, written as it is
	void End(Who eWho, PlayerTypes eAttacker, int iArmy, PlayerTypes eCityOwner, int iCityID, int iUnits, int iStrength, int iReason);
	/// A combat unit died in a fight. Tribe = GetBarbarianTribe() of a barbarian, else -1
	void Kill(PlayerTypes eKiller, int iKillerTribe, PlayerTypes eKilled, int iKilledTribe, int iUnitType, int iX, int iY);
	/// A city changed hands or was destroyed (eNew = NO_PLAYER)
	void City(PlayerTypes eOld, PlayerTypes eNew, int iCityID, int iX, int iY, int iPopulation);
}

#endif
