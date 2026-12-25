// FuzzWorldParsers.cpp
//
// libFuzzer target for Cuberite's on-disk / binary / configuration file parsers:
//   - cSchematicFileSerializer::LoadFromSchematicString / SaveToSchematicString (.schematic GZip + NBT)
//   - cIniFile::ReadFile (via Linux memfd_create, zero disk I/O) + query/mutate APIs
//   - BiomeDef (StringToBiome / BiomeToString)
//   - cFastNBTWriter + cParsedNBT round-trip

#include "Globals.h"
#include "BiomeDef.h"
#include "BlockArea.h"
#include "IniFile.h"
#include "WorldStorage/FastNBT.h"
#include "WorldStorage/SchematicFileSerializer.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

void FuzzSchematic(const uint8_t * a_Data, size_t a_Size)
{
	cBlockArea BA;
	try
	{
		cSchematicFileSerializer::LoadFromSchematicString(
			BA,
			{ reinterpret_cast<const std::byte *>(a_Data), a_Size }
		);
		// Round-trip save if small enough:
		if ((BA.GetBlockCount() > 0) && (BA.GetBlockCount() <= 4096))
		{
			auto Saved = cSchematicFileSerializer::SaveToSchematicString(BA);
			cBlockArea BA2;
			cSchematicFileSerializer::LoadFromSchematicString(BA2, Saved.GetView());
		}
	}
	catch (const std::exception &)
	{
		// Expected for malformed GZip or schematic NBT.
	}
}

void FuzzIniFile(FuzzedDataProvider & a_FDP)
{
	const bool CaseSensitive = a_FDP.ConsumeBool();
	const AString QueryKey = a_FDP.ConsumeRandomLengthString(32);
	const AString QueryVal = a_FDP.ConsumeRandomLengthString(32);
	const AString Content = a_FDP.ConsumeRemainingBytesAsString();

	const int Fd = memfd_create("fuzz_ini", MFD_CLOEXEC);
	if (Fd < 0)
	{
		return;
	}
	if (!Content.empty())
	{
		const ssize_t Written = write(Fd, Content.data(), Content.size());
		(void)Written;
	}
	lseek(Fd, 0, SEEK_SET);

	const AString Path = "/proc/self/fd/" + std::to_string(Fd);
	cIniFile Ini;
	if (CaseSensitive)
	{
		Ini.CaseSensitive();
	}
	if (Ini.ReadFile(Path, false))
	{
		(void)Ini.GetNumKeys();
		(void)Ini.GetValue(QueryKey, QueryVal, "default");
		(void)Ini.GetValueI(QueryKey, QueryVal, 0);
		(void)Ini.GetValueF(QueryKey, QueryVal, 0.0);
		(void)Ini.GetValueB(QueryKey, QueryVal, false);
		(void)Ini.KeyExists(QueryKey);
		(void)Ini.HasValue(QueryKey, QueryVal);
		for (int k = 0; (k < Ini.GetNumKeys()) && (k < 16); ++k)
		{
			const AString KN = Ini.GetKeyName(k);
			const int NV = Ini.GetNumValues(k);
			for (int v = 0; (v < NV) && (v < 16); ++v)
			{
				(void)Ini.GetValueName(k, v);
				(void)Ini.GetValue(k, v);
			}
			(void)Ini.GetValues(KN);
		}
		// Exercise integer-indexed APIs with arbitrary signed IDs (including noID = -1):
		for (int t = 0; t < 4; ++t)
		{
			const int KeyID = a_FDP.ConsumeIntegralInRange<int>(-3, 20);
			const int ValID = a_FDP.ConsumeIntegralInRange<int>(-3, 20);
			(void)Ini.FindValue(KeyID, QueryVal);
			(void)Ini.GetKeyName(KeyID);
			(void)Ini.GetNumValues(KeyID);
			(void)Ini.GetValueName(KeyID, ValID);
			(void)Ini.GetValue(KeyID, ValID, "def");
			(void)Ini.SetValue(KeyID, ValID, "v");
			(void)Ini.GetNumKeyComments(KeyID);
			(void)Ini.AddKeyComment(KeyID, "comment");
			(void)Ini.GetKeyComment(KeyID, ValID);
			(void)Ini.DeleteKeyComment(KeyID, ValID);
			(void)Ini.DeleteValueByID(KeyID, ValID);
			(void)Ini.DeleteKeyComments(KeyID);
			(void)Ini.GetHeaderComment(ValID);
			(void)Ini.DeleteHeaderComment(ValID);
		}
		Ini.SetValue(QueryKey, QueryVal, "updated");
		Ini.DeleteValue(QueryKey, QueryVal);
		Ini.DeleteKey(QueryKey);
	}
	close(Fd);
}

void FuzzBiomeAndRawSchematicNBT(FuzzedDataProvider & a_FDP)
{
	const AString BiomeStr = a_FDP.ConsumeRandomLengthString(64);
	const EMCSBiome B = StringToBiome(BiomeStr);
	(void)BiomeToString(B);

	// Also feed GZip-compressed arbitrary NBT into LoadFromSchematicString so the fuzzer
	// can bypass GZip CRC/header friction and directly mutate Schematic NBT fields:
	const auto RawNBT = a_FDP.ConsumeRemainingBytes<std::byte>();
	if (!RawNBT.empty())
	{
		try
		{
			auto GZ = Compression::Compressor().CompressGZip({ RawNBT.data(), RawNBT.size() });
			FuzzSchematic(reinterpret_cast<const uint8_t *>(GZ.GetView().data()), GZ.GetView().size());
		}
		catch (const std::exception &)
		{
		}
	}
}

void FuzzStructuredSchematicNBT(FuzzedDataProvider & a_FDP)
{
	cFastNBTWriter Writer;
	const Int16 W = a_FDP.ConsumeIntegralInRange<Int16>(-2, 12);
	const Int16 H = a_FDP.ConsumeIntegralInRange<Int16>(-2, 12);
	const Int16 L = a_FDP.ConsumeIntegralInRange<Int16>(-2, 12);
	Writer.AddShort("Width", W);
	Writer.AddShort("Height", H);
	Writer.AddShort("Length", L);
	if (a_FDP.ConsumeBool())
	{
		Writer.AddInt("WEOffsetX", a_FDP.ConsumeIntegralInRange<int>(-100, 100));
		Writer.AddInt("WEOffsetY", a_FDP.ConsumeIntegralInRange<int>(-100, 100));
		Writer.AddInt("WEOffsetZ", a_FDP.ConsumeIntegralInRange<int>(-100, 100));
	}
	const size_t BlocksLen = a_FDP.ConsumeIntegralInRange<size_t>(0, 512);
	const size_t DataLen = a_FDP.ConsumeIntegralInRange<size_t>(0, 512);
	const std::string Blocks = a_FDP.ConsumeBytesAsString(BlocksLen);
	const std::string Data = a_FDP.ConsumeBytesAsString(DataLen);
	Writer.AddByteArray("Blocks", Blocks.data(), Blocks.size());
	Writer.AddByteArray("Data", Data.data(), Data.size());
	Writer.Finish();

	try
	{
		auto GZ = Compression::Compressor().CompressGZip(Writer.GetResult());
		FuzzSchematic(reinterpret_cast<const uint8_t *>(GZ.GetView().data()), GZ.GetView().size());
	}
	catch (const std::exception &)
	{
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size == 0)
	{
		return 0;
	}
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);

	switch (Mode)
	{
		case 0:
		{
			const auto Bytes = FDP.ConsumeRemainingBytes<uint8_t>();
			FuzzSchematic(Bytes.data(), Bytes.size());
			break;
		}
		case 1:
		{
			FuzzIniFile(FDP);
			break;
		}
		case 2:
		{
			FuzzBiomeAndRawSchematicNBT(FDP);
			break;
		}
		default:
		{
			FuzzStructuredSchematicNBT(FDP);
			break;
		}
	}
	return 0;
}
