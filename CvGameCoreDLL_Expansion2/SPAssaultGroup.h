#pragma once

// Count line troops within two tiles and batteries with a real firing solution.
// A hybrid can fill either
// vacancy, but it cannot be its own supporting battery.
struct SPAssaultGroup
{
	enum Role { COMPLETE, CAPTURER, BATTERY, ESCORT };
	int line, ranged, hybrid, adjacent;

	void Add(bool capture, bool fire, int distance)
	{
		if(distance > 2)
			capture = false;
		if(capture && distance == 1)
			++adjacent;
		if(capture && fire)
			++hybrid;
		else if(capture)
			++line;
		else if(fire)
			++ranged;
	}

	bool Supported() const
	{
		return line + hybrid > 0 && ranged + hybrid > 0 && line + ranged + hybrid > 1;
	}

	Role Need(bool approach, bool breached) const
	{
		if((!line && !hybrid) || (approach && !adjacent))
			return CAPTURER;
		if(!breached && !Supported())
			return BATTERY;
		if(line + hybrid < 2)
			return ESCORT;
		return COMPLETE;
	}

	// Once the first order is issued, fill the other vacancy. A reserve
	// still marching toward the city is not a reason to send a duplicate.
	Role Next(bool approach, bool breached, Role previous) const
	{
		Role need = Need(approach, breached);
		if(need != previous || need == COMPLETE)
			return need;
		if(need == CAPTURER)
			return !breached && !Supported() && !ranged && !hybrid ? BATTERY : ESCORT;
		return need == BATTERY && line + hybrid < 2 ? ESCORT : COMPLETE;
	}

	// Moving into contact and authorizing melee are separate decisions.
	// A credible volley opens another opportunity next turn. A token
	// bombardment with no follow-up belongs to ordinary field tactics.
	static bool Press(int hp, int expected, int shots, bool finisher, bool advanced)
	{
		if(finisher && expected >= hp)
			return true;
		return hp > 1 && shots > 0 && (advanced || 4 * shots >= hp);
	}
};

// One land assault per tactical update. Never retain a unit or plot pointer.
// Appointments are hints, subject to the same availability, legality and
// safety checks as a new recruit on the next board.
struct SPMuster
{
	int plot, enemy, acquired, treaty, turn;
	int line, battery, escort;

	void Clear()
	{
		plot = enemy = acquired = treaty = turn = -1;
		line = battery = escort = -1;
	}

	bool Continuing(int site, int owner, int taken, int peace, int now) const
	{
		return plot >= 0 && plot == site && enemy == owner && acquired == taken &&
			treaty == peace && turn == now - 1;
	}

	int& Assignment(SPAssaultGroup::Role role)
	{
		return role == SPAssaultGroup::BATTERY ? battery :
			(role == SPAssaultGroup::ESCORT ? escort : line);
	}

	void Assign(SPAssaultGroup::Role role, int id)
	{
		if(line == id) line = -1;
		if(battery == id) battery = -1;
		if(escort == id) escort = -1;
		Assignment(role) = id;
	}
};

// Compare legal combinations, not just the strongest adjacent attacker.
// A hybrid's own ranged shot must be deducted before reserving its melee.
struct SPVolley
{
	int needed, shots;
	enum Rank { FIRE, ASSAULT, FINISH, SURVIVE };

	Rank Evaluate(int melee, int ownShot, bool survives, bool hybrid) const
	{
		if(needed <= 1 || melee + shots - ownShot >= needed)
			return survives ? SURVIVE : FINISH;
		return hybrid ? FIRE : ASSAULT;
	}
};
