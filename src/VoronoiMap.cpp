
// VoronoiMap.cpp

// Implements the cVoronoiMap class that implements a Voronoi algorithm over a noise to produce a map

#include "Globals.h"
#include "VoronoiMap.h"





#if defined(__clang__)
__attribute__((no_sanitize("unsigned-integer-overflow")))
#endif
cVoronoiMap::cVoronoiMap(int a_Seed, int a_CellSize, int a_JitterSize) :
	m_Noise1(static_cast<int>(static_cast<UInt32>(a_Seed) + 1U)),
	m_Noise2(static_cast<int>(static_cast<UInt32>(a_Seed) + 2U)),
	m_Noise3(static_cast<int>(static_cast<UInt32>(a_Seed) + 3U)),
	m_CellSize(std::max(a_CellSize, 2)),
	m_JitterSize(Clamp(a_JitterSize, 1, std::max(a_CellSize, 2))),
	m_OddRowOffset(0),
	m_CurrentCellX(9999999),  // Cell coords that are definitely out of the range for normal generator, so that the first query will overwrite them
	m_CurrentCellZ(9999999)
{
}





void cVoronoiMap::SetCellSize(int a_CellSize)
{
	a_CellSize = std::max(a_CellSize, 2);  // Cell size must be at least 2
	m_CellSize = a_CellSize;

	// For compatibility with previous version, which didn't have the jitter, we set jitter here as well.
	m_JitterSize = a_CellSize;
}





void cVoronoiMap::SetJitterSize(int a_JitterSize)
{
	m_JitterSize = Clamp(a_JitterSize, 1, m_CellSize);
}





void cVoronoiMap::SetOddRowOffset(int a_OddRowOffset)
{
	m_OddRowOffset = Clamp(a_OddRowOffset, -m_CellSize, m_CellSize);
}





int cVoronoiMap::GetValueAt(int a_X, int a_Y)
{
	int SeedX, SeedY, MinDist2;
	return GetValueAt(a_X, a_Y, SeedX, SeedY, MinDist2);
}





int cVoronoiMap::GetValueAt(int a_X, int a_Y, int & a_MinDist)
{
	int SeedX, SeedY, MinDist2;
	int res = GetValueAt(a_X, a_Y, SeedX, SeedY, MinDist2);
	const double Dx = static_cast<double>(a_X) - static_cast<double>(SeedX);
	const double Dy = static_cast<double>(a_Y) - static_cast<double>(SeedY);
	const double Dist = Dx * Dx + Dy * Dy;
	a_MinDist = (Dist >= static_cast<double>(std::numeric_limits<int>::max())) ? std::numeric_limits<int>::max() : static_cast<int>(Dist);
	return res;
}





int cVoronoiMap::GetValueAt(
	int a_X, int a_Y,  // Coords to query
	int & a_NearestSeedX, int & a_NearestSeedY,  // Coords of the closest cell
	int & a_MinDist2  // Distance to the second closest cell
)
{
	int CellX = a_X / m_CellSize;
	int CellY = a_Y / m_CellSize;

	UpdateCell(CellX, CellY);

	// Get 5x5 neighboring cell seeds, compare distance to each. Return the value in the minimum-distance cell
	int NearestSeedX = 0, NearestSeedY = 0;
	double MinDist = std::numeric_limits<double>::infinity();
	double MinDist2 = std::numeric_limits<double>::infinity();
	int res = 0;  // Will be overridden
	for (int x = 0; x < 5; x++)
	{
		for (int y = 0; y < 5; y++)
		{
			int SeedX = m_SeedX[x][y];
			int SeedY = m_SeedZ[x][y];

			const double Dx = static_cast<double>(SeedX) - static_cast<double>(a_X);
			const double Dy = static_cast<double>(SeedY) - static_cast<double>(a_Y);
			const double Dist = Dx * Dx + Dy * Dy;
			if (Dist < MinDist)
			{
				NearestSeedX = SeedX;
				NearestSeedY = SeedY;
				MinDist2 = MinDist;
				MinDist = Dist;
				res = m_Noise3.IntNoise2DInt(x + CellX - 2, y + CellY - 2);
			}
			else if (Dist < MinDist2)
			{
				MinDist2 = Dist;
			}
		}  // for z
	}  // for x

	a_NearestSeedX = NearestSeedX;
	a_NearestSeedY = NearestSeedY;
	a_MinDist2 = (MinDist2 >= static_cast<double>(std::numeric_limits<int>::max())) ? std::numeric_limits<int>::max() : static_cast<int>(MinDist2);
	return res;
}





void cVoronoiMap::FindNearestSeeds(
	int a_X, int a_Y,
	int & a_NearestSeedX, int & a_NearestSeedY,
	int & a_SecondNearestSeedX, int & a_SecondNearestSeedY
)
{
	int CellX = a_X / m_CellSize;
	int CellY = a_Y / m_CellSize;

	UpdateCell(CellX, CellY);

	// Get 5x5 neighboring cell seeds, compare distance to each. Return the value in the minimum-distance cell
	int NearestSeedX = 0, NearestSeedY = 0;
	int SecondNearestSeedX = 0, SecondNearestSeedY = 0;
	double MinDist = std::numeric_limits<double>::infinity();
	double MinDist2 = std::numeric_limits<double>::infinity();
	for (int x = 0; x < 5; x++)
	{
		for (int y = 0; y < 5; y++)
		{
			int SeedX = m_SeedX[x][y];
			int SeedY = m_SeedZ[x][y];

			const double Dx = static_cast<double>(SeedX) - static_cast<double>(a_X);
			const double Dy = static_cast<double>(SeedY) - static_cast<double>(a_Y);
			const double Dist = Dx * Dx + Dy * Dy;
			if (Dist < MinDist)
			{
				SecondNearestSeedX = NearestSeedX;
				SecondNearestSeedY = NearestSeedY;
				MinDist2 = MinDist;
				NearestSeedX = SeedX;
				NearestSeedY = SeedY;
				MinDist = Dist;
			}
			else if (Dist < MinDist2)
			{
				SecondNearestSeedX = SeedX;
				SecondNearestSeedY = SeedY;
				MinDist2 = Dist;
			}
		}  // for z
	}  // for x

	a_NearestSeedX = NearestSeedX;
	a_NearestSeedY = NearestSeedY;
	a_SecondNearestSeedX = SecondNearestSeedX;
	a_SecondNearestSeedY = SecondNearestSeedY;
}





#if defined(__clang__)
__attribute__((no_sanitize("unsigned-integer-overflow")))
#endif
void cVoronoiMap::UpdateCell(int a_CellX, int a_CellZ)
{
	// If the specified cell is currently cached, bail out:
	if ((a_CellX == m_CurrentCellX) && (a_CellZ == m_CurrentCellZ))
	{
		return;
	}

	// Update the cell cache for the new cell position (unsigned wraparound avoids signed overflow on huge m_CellSize):
	const UInt32 CellSizeU = static_cast<UInt32>(m_CellSize);
	int NoiseBaseX = a_CellX - 2;
	int NoiseBaseZ = a_CellZ - 2;
	for (int x = 0; x < 5; x++)
	{
		const UInt32 BaseX = static_cast<UInt32>(NoiseBaseX + x) * CellSizeU;
		const UInt32 OddRowOffset = static_cast<UInt32>(((NoiseBaseX + x) & 0x01) * m_OddRowOffset);
		for (int z = 0; z < 5; z++)
		{
			int OffsetX = (m_Noise1.IntNoise2DInt(NoiseBaseX + x, NoiseBaseZ + z) / 8) % m_JitterSize;
			int OffsetZ = (m_Noise2.IntNoise2DInt(NoiseBaseX + x, NoiseBaseZ + z) / 8) % m_JitterSize;
			m_SeedX[x][z] = static_cast<int>(BaseX + static_cast<UInt32>(OffsetX));
			m_SeedZ[x][z] = static_cast<int>(static_cast<UInt32>(NoiseBaseZ + z) * CellSizeU + OddRowOffset + static_cast<UInt32>(OffsetZ));
		}  // for z
	}  // for x
	m_CurrentCellX = a_CellX;
	m_CurrentCellZ = a_CellZ;
}




