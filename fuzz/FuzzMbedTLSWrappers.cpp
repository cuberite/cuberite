// FuzzMbedTLSWrappers.cpp
// libFuzzer harness for Cuberite's src/mbedTLS++ wrapper classes:
//   - cX509Cert::Parse (DER & PEM certificate chains)
//   - cCryptoKey::ParsePublic / ParsePrivate / Encrypt / Decrypt
//   - cRsaPrivateKey::Decrypt
//   - cAesCfb128Encryptor / cAesCfb128Decryptor roundtrip
//   - cSha1Checksum::Update / Finalize / DigestToJava
//   - cBufferedSslContext (in-memory TLS server & client handshakes and record framing)

#include "Globals.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "mbedTLS++/AesCfb128Decryptor.h"
#include "mbedTLS++/AesCfb128Encryptor.h"
#include "mbedTLS++/BufferedSslContext.h"
#include "mbedTLS++/CryptoKey.h"
#include "mbedTLS++/CtrDrbgContext.h"
#include "mbedTLS++/RsaPrivateKey.h"
#include "mbedTLS++/Sha1Checksum.h"
#include "mbedTLS++/SslConfig.h"
#include "mbedTLS++/X509Cert.h"

#include <mbedtls/x509_crt.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>


namespace
{

// Static test RSA key + self-signed certificate for server-mode TLS handshake fuzzing
// (generated once at startup or parsed from a fixed test RSA-1024 cert/key pair).
struct SslTestFixtures
{
	std::shared_ptr<cSslConfig> ServerConfig;
	std::shared_ptr<cSslConfig> ClientConfig;
	cRsaPrivateKey ServerRsaKey;

	SslTestFixtures()
	{
		ServerRsaKey.Generate(1024);

		// Ephemeral test-only self-signed ECDSA P-256 certificate & private key (valid 2026-2036):
		static const char kTestCertPem[] =
			"-----BEGIN CERTIFICATE-----\n"
			"MIIBhzCCAS2gAwIBAgIULMjzPCs/C8rC4hGKNrtoU+yGvmcwCgYIKoZIzj0EAwIw\n"
			"GTEXMBUGA1UEAwwOY3ViZXJpdGUubG9jYWwwHhcNMjYxMjI0MTkwMzIyWhcNMzYx\n"
			"MjIxMTkwMzIyWjAZMRcwFQYDVQQDDA5jdWJlcml0ZS5sb2NhbDBZMBMGByqGSM49\n"
			"AgEGCCqGSM49AwEHA0IABNU+vVMrbwhNY6tOnLOWF0cc5H75i9lUr0UHqlzEnLY3\n"
			"0mOiVfJTaIeeIXnCiqcH+kmCoNLZLk8/1ArQNmxFNTajUzBRMB0GA1UdDgQWBBSq\n"
			"OnbSHYsAMREK2VtQMX4S0t9kbjAfBgNVHSMEGDAWgBSqOnbSHYsAMREK2VtQMX4S\n"
			"0t9kbjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0gAMEUCIQCOP1Wx9GpW\n"
			"5Fy2FrZ8qUkQo78UVZRINuP2N9pH3QbrlwIgX8p8IDd4WuL82kP8jgGi+WeFKQS+\n"
			"WfQxzTeLe/Cpadw=\n"
			"-----END CERTIFICATE-----\n";

		static const char kTestKeyPem[] =
			"-----BEGIN PRIVATE KEY-----\n"
			"MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgbcfd491Is9sTrczs\n"
			"4hE/3l8o8mnJNJfD1DtXDIMK1LuhRANCAATVPr1TK28ITWOrTpyzlhdHHOR++YvZ\n"
			"VK9FB6pcxJy2N9JjolXyU2iHniF5woqnB/pJgqDS2S5PP9QK0DZsRTU2\n"
			"-----END PRIVATE KEY-----\n";

		ClientConfig = cSslConfig::MakeDefaultConfig(true);
		ClientConfig->SetAuthMode(eSslAuthMode::None);

		ServerConfig = cSslConfig::MakeDefaultConfig(false);
		ServerConfig->SetAuthMode(eSslAuthMode::None);
		auto Cert = std::make_shared<cX509Cert>();
		auto Key = std::make_shared<cCryptoKey>();
		int rcCert = Cert->Parse(kTestCertPem, sizeof(kTestCertPem) - 1);
		int rcKey = Key->ParsePrivate(kTestKeyPem, sizeof(kTestKeyPem) - 1, "");
		if ((rcCert == 0) && (rcKey == 0))
		{
			ServerConfig->SetOwnCert(Cert, Key);
		}
	}
};

SslTestFixtures & GetFixtures()
{
	static SslTestFixtures Fixtures;
	return Fixtures;
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2)
	{
		return 0;
	}

	const uint8_t Mode = Data[0] % 7;
	const uint8_t * Payload = Data + 1;
	const size_t PayloadSize = Size - 1;

	switch (Mode)
	{
		case 0:
		{
			// cX509Cert::Parse (DER and NUL-terminated PEM)
			cX509Cert Cert;
			(void)Cert.Parse(Payload, PayloadSize);

			// Also try NUL-terminated copy to exercise PEM parser paths:
			AString Pem(reinterpret_cast<const char *>(Payload), PayloadSize);
			cX509Cert CertPem;
			(void)CertPem.Parse(Pem.c_str(), Pem.size() + 1);
			break;
		}

		case 1:
		{
			// cCryptoKey::ParsePublic & ParsePrivate
			cCryptoKey PubKey;
			if (PubKey.ParsePublic(Payload, PayloadSize) == 0 && PubKey.IsValid())
			{
				Byte Out[512];
				Byte Plain[16] = { 1, 2, 3, 4 };
				(void)PubKey.Encrypt(Plain, sizeof(Plain), Out, sizeof(Out));
			}

			AString Str(reinterpret_cast<const char *>(Payload), PayloadSize);
			cCryptoKey PrivKey;
			(void)PrivKey.ParsePrivate(Str.c_str(), Str.size() + 1, "fuzz");
			cCryptoKey PrivKeyNoPass;
			(void)PrivKeyNoPass.ParsePrivate(Payload, PayloadSize, "");
			break;
		}

		case 2:
		{
			// cRsaPrivateKey::Decrypt with fuzzed ciphertext
			auto & Fixtures = GetFixtures();
			Byte Out[256];
			size_t InLen = std::min<size_t>(PayloadSize, 256);
			(void)Fixtures.ServerRsaKey.Decrypt(
				{ reinterpret_cast<const std::byte *>(Payload), InLen },
				Out,
				sizeof(Out)
			);
			break;
		}

		case 3:
		{
			// cAesCfb128Encryptor / cAesCfb128Decryptor roundtrip with arbitrary chunk splits
			if (PayloadSize < 32)
			{
				return 0;
			}
			Byte Key[16];
			Byte IV[16];
			std::memcpy(Key, Payload, 16);
			std::memcpy(IV, Payload + 16, 16);
			const Byte * Plain = Payload + 32;
			const size_t PlainLen = PayloadSize - 32;

			cAesCfb128Encryptor Enc;
			cAesCfb128Decryptor Dec;
			Enc.Init(Key, IV);
			Dec.Init(Key, IV);

			std::vector<Byte> Buf(Plain, Plain + PlainLen);
			if (!Buf.empty())
			{
				// Encrypt in two chunks to exercise streaming IV state:
				size_t Split = Buf.size() / 2;
				if (Split > 0)
				{
					Enc.ProcessData(reinterpret_cast<std::byte *>(Buf.data()), Split);
				}
				Enc.ProcessData(reinterpret_cast<std::byte *>(Buf.data() + Split), Buf.size() - Split);

				// Decrypt in one pass and verify exact roundtrip:
				Dec.ProcessData(reinterpret_cast<std::byte *>(Buf.data()), Buf.size());
				if (std::memcmp(Buf.data(), Plain, PlainLen) != 0)
				{
					__builtin_trap();
				}
			}
			break;
		}

		case 4:
		{
			// cSha1Checksum streaming + Java digest formatting
			cSha1Checksum Sha1;
			size_t Half = PayloadSize / 2;
			if (Half > 0)
			{
				Sha1.Update(Payload, Half);
			}
			Sha1.Update(Payload + Half, PayloadSize - Half);
			cSha1Checksum::Checksum Digest;
			Sha1.Finalize(Digest);
			AString Hex;
			cSha1Checksum::DigestToJava(Digest, Hex);
			(void)Hex.size();
			break;
		}

		case 5:
		{
			// cBufferedSslContext in TLS client mode fed fuzzed server bytes
			auto & Fixtures = GetFixtures();
			cBufferedSslContext Ssl(64000);
			if (Ssl.Initialize(Fixtures.ClientConfig) != 0)
			{
				return 0;
			}
			Ssl.SetExpectedPeerName("localhost");

			// Feed incoming data in chunks and step handshake + read/write:
			size_t Offset = 0;
			char Scratch[512];
			for (int Step = 0; Step < 8; ++Step)
			{
				if (Offset < PayloadSize)
				{
					size_t Chunk = std::min<size_t>(PayloadSize - Offset, 1024);
					size_t Written = Ssl.WriteIncoming(Payload + Offset, Chunk);
					Offset += Written;
				}
				int Res = Ssl.Handshake();
				(void)Ssl.ReadOutgoing(Scratch, sizeof(Scratch));
				if (Res == 0)
				{
					(void)Ssl.ReadPlain(Scratch, sizeof(Scratch));
					(void)Ssl.WritePlain("ping", 4);
					(void)Ssl.NotifyClose();
					break;
				}
				if ((Res != MBEDTLS_ERR_SSL_WANT_READ) && (Res != MBEDTLS_ERR_SSL_WANT_WRITE))
				{
					break;
				}
			}
			break;
		}

		case 6:
		{
			// cBufferedSslContext in TLS server mode fed fuzzed client bytes (ClientHello, etc.)
			auto & Fixtures = GetFixtures();
			cBufferedSslContext Ssl(64000);
			if (Ssl.Initialize(Fixtures.ServerConfig) != 0)
			{
				return 0;
			}

			size_t Offset = 0;
			char Scratch[512];
			for (int Step = 0; Step < 8; ++Step)
			{
				if (Offset < PayloadSize)
				{
					size_t Chunk = std::min<size_t>(PayloadSize - Offset, 1024);
					size_t Written = Ssl.WriteIncoming(Payload + Offset, Chunk);
					Offset += Written;
				}
				int Res = Ssl.Handshake();
				(void)Ssl.ReadOutgoing(Scratch, sizeof(Scratch));
				if (Res == 0)
				{
					(void)Ssl.ReadPlain(Scratch, sizeof(Scratch));
					(void)Ssl.NotifyClose();
					break;
				}
				if ((Res != MBEDTLS_ERR_SSL_WANT_READ) && (Res != MBEDTLS_ERR_SSL_WANT_WRITE))
				{
					break;
				}
			}
			break;
		}
	}

	return 0;
}
