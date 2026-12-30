/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two interactive Software
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.
	All other marks and trademarks are the property of their respective owners.
	All rights reserved.
	------------------------------------------------------------------------------------------------------- */

#include "CvGameCoreDLLPCH.h"
#include "CvCentralTreasury.h"
#include "CvPlayer.h"
#include "CvCity.h"
#include "CvGameCoreUtils.h"

#include "LintFree.h"

// Missing or non-positive values disable the related treasury behaviour
// instead of falling back to a number baked into the code.
static int SuzerainTreasuryDefine(const char* szName)
{
	return GC.getDefineINT(szName, false);
}

CvCentralTreasury::CvCentralTreasury(void)
	: m_pPlayer(NULL)
{
}

CvCentralTreasury::~CvCentralTreasury(void)
{
	Uninit();
}

void CvCentralTreasury::Init(CvPlayer* pPlayer)
{
	m_pPlayer = pPlayer;
}

void CvCentralTreasury::Uninit(void)
{
	m_pPlayer = NULL;
}

// Main entry point - called each turn
void CvCentralTreasury::DoTurn(void)
{
	if (m_pPlayer == NULL) return;
	if (!m_pPlayer->isAlive()) return;
	if (!MOD_GLOBAL_SUZERAIN) return;

	// Step 1: Collect revenue (already handled by DoProvinceTreasuryTurn)
	// Step 2: Allocate budgets based on needs
	AllocateBudgets();

	// Step 3: Handle emergency transfers between provinces
	HandleEmergencyTransfers();
}

// Allocate budgets to each province based on needs
void CvCentralTreasury::AllocateBudgets(void)
{
	if (m_pPlayer == NULL) return;

	int iProvinceCount = m_pPlayer->GetProvinceCount();
	if (iProvinceCount <= 0) return;

	const int iShare = std::min(100, SuzerainTreasuryDefine("SUZERAIN_TREASURY_DISTRIBUTE_PERCENT"));
	if (iShare <= 0) return;
	const int iPool = (int)((long long)m_pPlayer->GetTreasury()->GetGold() * iShare / 100);
	if (iPool <= 0) return;

	std::vector<long long> weights(iProvinceCount, 0);
	long long iTotalWeight = 0;
	for (int iProv = 0; iProv < iProvinceCount; ++iProv)
	{
		if (m_pPlayer->IsCapitalProvince(iProv)) continue;
		int iCities = m_pPlayer->GetProvinceCityCount(iProv);
		if (iCities <= 0 || m_pPlayer->GetProvinceTreasury(iProv) >= m_pPlayer->GetProvinceTreasuryCap(iProv)) continue;
		weights[iProv] = (long long)iCities * GetProvincePriorityModifier(iProv);
		iTotalWeight += weights[iProv];
	}
	if (iTotalWeight <= 0) return;
	for (int iProv = 0; iProv < iProvinceCount; ++iProv)
	{
		if (weights[iProv] <= 0) continue;
		int iBudget = (int)(iPool * weights[iProv] / iTotalWeight);
		if (iBudget > 0) m_pPlayer->DepositProvinceTreasury(iProv, iBudget);
	}
}

// Get province priority modifier in percent (war, border, etc.)
int CvCentralTreasury::GetProvincePriorityModifier(int iProv) const
{
	if (m_pPlayer == NULL) return 100;

	int iPercent = 100;

	// War provinces need more resources (bonus only when configured)
	int iWarBonus = SuzerainTreasuryDefine("SUZERAIN_TREASURY_WAR_BONUS_PERCENT");
	if (iWarBonus > 0 && m_pPlayer->GetProvinceWar(iProv) > 0)
	{
		iPercent = iPercent * iWarBonus / 100;
	}

	// Border provinces need defensive preparations. A missing radius simply
	// turns the border check off.
	int iBorderRadius = SuzerainTreasuryDefine("SUZERAIN_TREASURY_BORDER_RADIUS");
	bool bBorder = false;
	if (iBorderRadius > 0)
	{
		int iCityLoop = 0;
		for (CvCity* pCity = m_pPlayer->firstCity(&iCityLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iCityLoop))
		{
			if (m_pPlayer->GetCityProvince(pCity->GetID()) != iProv)
				continue;

			for (int iRange = 1; iRange <= iBorderRadius && !bBorder; iRange++)
			{
				for (int dx = -iRange; dx <= iRange && !bBorder; dx++)
				{
					for (int dy = -iRange; dy <= iRange; dy++)
					{
						CvPlot* pPlot = GC.getMap().plot(pCity->getX() + dx, pCity->getY() + dy);
						if (pPlot != NULL && pPlot->getOwner() != NO_PLAYER && pPlot->getOwner() != m_pPlayer->GetID())
						{
							bBorder = true;
							break;
						}
					}
				}
			}
		}
	}

	int iBorderBonus = SuzerainTreasuryDefine("SUZERAIN_TREASURY_BORDER_BONUS_PERCENT");
	if (bBorder && iBorderBonus > 0)
	{
		iPercent = iPercent * iBorderBonus / 100;
	}

	return iPercent;
}

// Handle emergency transfers between provinces
void CvCentralTreasury::HandleEmergencyTransfers(void)
{
	if (m_pPlayer == NULL) return;

	int iProvinceCount = m_pPlayer->GetProvinceCount();
	if (iProvinceCount <= 1) return;

	int iRichPercent = SuzerainTreasuryDefine("SUZERAIN_TREASURY_RICH_PERCENT");
	int iPoorPercent = std::min(100, SuzerainTreasuryDefine("SUZERAIN_TREASURY_POOR_PERCENT"));
	if (iRichPercent <= 0 || iPoorPercent <= 0)
		return; // transfer thresholds not configured

	// Build list of rich and poor provinces
	std::vector<int> vRichProvinces;
	std::vector<int> vPoorProvinces;

	for (int iProv = 0; iProv < iProvinceCount; iProv++)
	{
		if (m_pPlayer->IsCapitalProvince(iProv)) continue;

		int iTreasury = m_pPlayer->GetProvinceTreasury(iProv);
		int iCap = m_pPlayer->GetProvinceTreasuryCap(iProv);

		// Richness is relative to the minimum reserve (the poor threshold).
		const int iReserve = (int)((long long)iCap * iPoorPercent / 100);
		if (iCap <= 0 || m_pPlayer->GetProvinceCityCount(iProv) <= 0) continue;
		if (iTreasury > (long long)iReserve * iRichPercent / 100 && iTreasury > iReserve)
		{
			vRichProvinces.push_back(iProv);
		}
		else if (iTreasury < iReserve)
		{
			vPoorProvinces.push_back(iProv);
		}
	}

	// Transfer from rich to poor
	for (size_t i = 0; i < vRichProvinces.size() && !vPoorProvinces.empty(); i++)
	{
		int iFrom = vRichProvinces[i];
		int iFromTreasury = m_pPlayer->GetProvinceTreasury(iFrom);
		int iFromCap = m_pPlayer->GetProvinceTreasuryCap(iFrom);
		int iSurplus = iFromTreasury - (int)((long long)iFromCap * iPoorPercent / 100);

		if (iSurplus <= 0) continue;

		// Find poorest province
		int iBestTo = -1;
		int iBestDeficit = 0;
		for (size_t j = 0; j < vPoorProvinces.size(); j++)
		{
			int iTo = vPoorProvinces[j];
			int iToTreasury = m_pPlayer->GetProvinceTreasury(iTo);
			int iToCap = m_pPlayer->GetProvinceTreasuryCap(iTo);
			int iDeficit = (int)((long long)iToCap * iPoorPercent / 100) - iToTreasury;

			if (iDeficit > iBestDeficit)
			{
				iBestDeficit = iDeficit;
				iBestTo = iTo;
			}
		}

		int iTransferPercent = SuzerainTreasuryDefine("SUZERAIN_TREASURY_TRANSFER_PERCENT");
		if (iTransferPercent <= 0) continue; // transfers not configured

		if (iBestTo >= 0 && iBestDeficit > 0)
		{
			// Transfer amount: a configured share of the surplus, capped by the deficit
			int iTransfer = std::min((int)((long long)iSurplus * std::min(100, iTransferPercent) / 100), iBestDeficit);

			if (iTransfer > 0)
			{
				m_pPlayer->ChangeProvinceTreasury(iFrom, -iTransfer);
				m_pPlayer->ChangeProvinceTreasury(iBestTo, iTransfer);

				// Add report to both provinces; transfer types are distinct
				// from raid/buy so the report UI does not misread them.
				m_pPlayer->AddProvinceReport(iFrom,
					CvPlayer::SuzerainReportType("SUZERAIN_REPORT_TRANSFER_OUT", 8), iBestTo, iTransfer);
				m_pPlayer->AddProvinceReport(iBestTo,
					CvPlayer::SuzerainReportType("SUZERAIN_REPORT_TRANSFER_IN", 9), iFrom, iTransfer);

				// Remove from poor list if now satisfied
				int iNewBalance = m_pPlayer->GetProvinceTreasury(iBestTo);
				int iNewCap = m_pPlayer->GetProvinceTreasuryCap(iBestTo);
				if (iNewBalance >= (long long)iNewCap * iPoorPercent / 100)
				{
					vPoorProvinces.erase(std::remove(vPoorProvinces.begin(), vPoorProvinces.end(), iBestTo), vPoorProvinces.end());
				}
			}
		}
	}
}

// The aid debit follows DoGold. Negative income is rounded up to a whole gold
// so even a fractional deficit cannot consume the emergency cash next turn.
bool CvCentralTreasury::IsCoordinated() const
{
	return m_pPlayer && MOD_GLOBAL_SUZERAIN && m_pPlayer->IsSuzerainCiv() &&
		SuzerainTreasuryDefine("SUZERAIN_PROVINCE_COORDINATION") > 0;
}

int CvCentralTreasury::GetProtectedGold() const
{
	if (!IsCoordinated()) return 0;
	const long long rate = m_pPlayer->calculateGoldRateTimes100();
	const long long floor = std::max(0, SuzerainTreasuryDefine("SUZERAIN_TREASURY_MIN_GOLD"));
	return (int)std::min((long long)INT_MAX, floor + m_pPlayer->GetEconomicAidExpensePerTurn() +
		(rate < 0 ? (99 - rate) / 100 : 0));
}

static int ShareOf(int cash, int percent)
{
	return (int)((long long)cash * std::max(0, std::min(100, percent)) / 100);
}

int CvCentralTreasury::GetFundingTarget(int p) const
{
	if (!IsCoordinated() || m_pPlayer->IsCapitalProvince(p) || m_pPlayer->GetProvinceCityCount(p) <= 0) return 0;
	const int cap = m_pPlayer->GetProvinceTreasuryCap(p);
	const int reserve = ShareOf(cap, SuzerainTreasuryDefine("SUZERAIN_PROVINCE_TREASURY_RESERVE_PERCENT"));
	const int base = ShareOf(cap, SuzerainTreasuryDefine("SUZERAIN_TREASURY_POOR_PERCENT"));
	int scale = 100;
	if (m_pPlayer->GetProvinceWar(p) || m_pPlayer->GetProvinceMobilization())
		scale = std::max(scale, SuzerainTreasuryDefine("SUZERAIN_TREASURY_WAR_BONUS_PERCENT"));
	else if (m_pPlayer->GetProvinceBorder(p))
		scale = std::max(scale, SuzerainTreasuryDefine("SUZERAIN_TREASURY_BORDER_BONUS_PERCENT"));
	return std::max(reserve, (int)std::min((long long)cap, (long long)base * scale / 100));
}

// Proportional grants with largest remainders, ties by province ID. No
// iterative gold-by-gold loop and no lost budget when a small gap closes.
static std::vector<int> SplitProvincialGold(const std::vector<int>& gaps, int budget)
{
	long long total = 0;
	for (size_t p = 0; p < gaps.size(); ++p) total += gaps[p];
	if (total <= budget) return gaps;
	std::vector<int> result(gaps.size(), 0);
	if (budget <= 0) return result;
	std::vector<std::pair<long long, int> > order;
	int left = budget;
	for (size_t p = 0; p < gaps.size(); ++p)
	{
		if (gaps[p] <= 0) continue;
		const long long numerator = (long long)gaps[p] * budget;
		result[p] = (int)(numerator / total);
		left -= result[p];
		order.push_back(std::make_pair(-(numerator % total), (int)p));
	}
	std::sort(order.begin(), order.end());
	for (int n = 0; n < left; ++n) ++result[order[n].second];
	return result;
}

void CvCentralTreasury::SettleProvinces(const std::vector<int>& retention)
{
	if (!IsCoordinated() || !m_pPlayer->isAlive()) return;
	CvPlayer& owner = *m_pPlayer;
	const int count = owner.GetProvinceCount();
	if (!count || retention.size() != (size_t)count) return;
	const int floor = GetProtectedGold();
	const int reservePct = SuzerainTreasuryDefine("SUZERAIN_PROVINCE_TREASURY_RESERVE_PERCENT");
	const int richPct = SuzerainTreasuryDefine("SUZERAIN_TREASURY_RICH_PERCENT");
	const int transferPct = SuzerainTreasuryDefine("SUZERAIN_TREASURY_TRANSFER_PERCENT");
	const int share = SuzerainTreasuryDefine("SUZERAIN_TREASURY_DISTRIBUTE_PERCENT");
	std::vector<int> target(count), donors(count), reserve(count), grants(count);
	// Freeze export limits before retention and grants. Incoming money can
	// never be exported again in this settlement.
	for (int p = 0; p < count; ++p)
	{
		target[p] = GetFundingTarget(p);
		if (target[p] <= 0) continue;
		reserve[p] = ShareOf(owner.GetProvinceTreasuryCap(p), reservePct);
		const int balance = owner.GetProvinceTreasury(p);
		if (richPct > 0 && transferPct > 0 && owner.GetProvinceAutonomy(p) == 2 &&
			!owner.GetProvinceWar(p) && !owner.GetProvinceMobilization() &&
			balance > (long long)target[p] * richPct / 100)
			donors[p] = ShareOf(std::max(0, balance - target[p]), transferPct);
	}
	const std::vector<int> kept = SplitProvincialGold(retention, std::max(0, owner.GetTreasury()->GetGold() - floor));
	for (int p = 0; p < count; ++p)
		if (kept[p] > 0 && !owner.DepositProvinceTreasury(p, kept[p])) return;

	int pool = ShareOf(std::max(0, owner.GetTreasury()->GetGold() - floor), share);
	// Meet minimum reserves first, then active fronts, then ordinary needs.
	// Each pass sees actual deposits and the remaining donor envelopes.
	for (int pass = 0; pass < 3; ++pass)
	{
		std::vector<int> gap(count, 0);
		for (int p = 0; p < count; ++p)
		{
			if (pass == 1 && !owner.GetProvinceWar(p)) continue;
			gap[p] = std::max(0, (pass == 0 ? reserve[p] : target[p]) - owner.GetProvinceTreasury(p));
		}
		const std::vector<int> aid = SplitProvincialGold(gap, pool);
		for (int p = 0; p < count; ++p)
		{
			if (aid[p] <= 0 || !owner.DepositProvinceTreasury(p, aid[p])) continue;
			pool -= aid[p];
			gap[p] -= aid[p];
			grants[p] += aid[p];
		}
		for (int from = 0; from < count; ++from)
		{
			if (donors[from] <= 0) continue;
			const std::vector<int> send = SplitProvincialGold(gap, donors[from]);
			for (int to = 0; to < count; ++to)
			{
				const int amount = send[to];
				if (amount <= 0 || from == to || !owner.SpendProvinceTreasury(from, amount)) continue;
				owner.ChangeProvinceTreasury(to, amount);
				donors[from] -= amount;
				gap[to] -= amount;
				owner.AddProvinceReport(from, CvPlayer::SuzerainReportType("SUZERAIN_REPORT_TRANSFER_OUT", 8), to, amount);
				owner.AddProvinceReport(to, CvPlayer::SuzerainReportType("SUZERAIN_REPORT_TRANSFER_IN", 9), from, amount);
			}
		}
	}
	for (int p = 0; p < count; ++p)
		if (kept[p] || grants[p])
			owner.AddProvinceReport(p, CvPlayer::SuzerainReportType("SUZERAIN_REPORT_BUDGET", 18), kept[p], grants[p]);
}
