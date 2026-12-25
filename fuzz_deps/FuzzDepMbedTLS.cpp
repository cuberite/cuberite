// FuzzDepMbedTLS.cpp
// libFuzzer harness for vendored lib/mbedtls (3.6.8 LTS) + Cuberite's src/mbedTLS++/:
// Tests cX509Cert::Parse, mbedtls CRL/CSR parsing, cCryptoKey::ParsePublic / ParsePrivate,
// cBufferedSslContext server & client TLS handshake/record framing,
// cAesCfb128Encryptor / cAesCfb128Decryptor roundtrips, and cSha1Checksum.

#include "Globals.h"
#include "mbedTLS++/AesCfb128Decryptor.h"
#include "mbedTLS++/AesCfb128Encryptor.h"
#include "mbedTLS++/BufferedSslContext.h"
#include "mbedTLS++/CryptoKey.h"
#include "mbedTLS++/CtrDrbgContext.h"
#include "mbedTLS++/Sha1Checksum.h"
#include "mbedTLS++/SslConfig.h"
#include "mbedTLS++/X509Cert.h"

#include "mbedtls/x509_crl.h"
#include "mbedtls/x509_csr.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{

// Ephemeral test-only self-signed ECDSA P-256 certificate & private key (valid 2026-2036):
constexpr const char kTestCertPem[] =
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

constexpr const char kTestKeyPem[] =
	"-----BEGIN PRIVATE KEY-----\n"
	"MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgbcfd491Is9sTrczs\n"
	"4hE/3l8o8mnJNJfD1DtXDIMK1LuhRANCAATVPr1TK28ITWOrTpyzlhdHHOR++YvZ\n"
	"VK9FB6pcxJy2N9JjolXyU2iHniF5woqnB/pJgqDS2S5PP9QK0DZsRTU2\n"
	"-----END PRIVATE KEY-----\n";

struct TlsStaticConfigs
{
	std::shared_ptr<const cSslConfig> ServerConfig;
	std::shared_ptr<const cSslConfig> ClientConfig;

	TlsStaticConfigs()
	{
		auto srv = cSslConfig::MakeDefaultConfig(false);
		auto cert = std::make_shared<cX509Cert>();
		auto key = std::make_shared<cCryptoKey>();
		int rcCert = cert->Parse(kTestCertPem, sizeof(kTestCertPem) - 1);
		int rcKey = key->ParsePrivate(kTestKeyPem, sizeof(kTestKeyPem) - 1, "");
		if ((rcCert == 0) && (rcKey == 0))
		{
			srv->SetOwnCert(cert, key);
		}
		ServerConfig = srv;

		auto cli = cSslConfig::MakeDefaultConfig(true);
		cli->SetAuthMode(eSslAuthMode::None);
		ClientConfig = cli;
	}
};

const TlsStaticConfigs & GetConfigs()
{
	static const TlsStaticConfigs kConfigs;
	return kConfigs;
}

void FuzzX509(const uint8_t * Data, size_t Size)
{
	cX509Cert cert;
	if (cert.Parse(Data, Size) == 0)
	{
		// Parsed cleanly
	}

	// Also fuzz CRL and CSR parsing in mbedtls 3.6.8 (NUL-terminated copy for PEM support):
	std::vector<unsigned char> buf(Size + 1);
	if (Size > 0)
	{
		std::memcpy(buf.data(), Data, Size);
	}
	buf[Size] = 0;

	mbedtls_x509_crl crl;
	mbedtls_x509_crl_init(&crl);
	if (mbedtls_x509_crl_parse(&crl, buf.data(), buf.size()) == 0)
	{
		char info[512];
		(void)mbedtls_x509_crl_info(info, sizeof(info), "", &crl);
	}
	mbedtls_x509_crl_free(&crl);

	mbedtls_x509_csr csr;
	mbedtls_x509_csr_init(&csr);
	if (mbedtls_x509_csr_parse(&csr, buf.data(), buf.size()) == 0)
	{
		char info[512];
		(void)mbedtls_x509_csr_info(info, sizeof(info), "", &csr);
	}
	mbedtls_x509_csr_free(&csr);
}

void FuzzCryptoKey(const uint8_t * Data, size_t Size)
{
	// Public key parsing (both raw DER and NUL-terminated PEM candidate):
	{
		cCryptoKey pubKey;
		if (pubKey.ParsePublic(Data, Size) == 0 && pubKey.IsValid())
		{
			Byte plain[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
			Byte enc[512];
			(void)pubKey.Encrypt(plain, sizeof(plain), enc, sizeof(enc));
		}
	}
	{
		std::vector<unsigned char> nulTerm(Size + 1);
		if (Size > 0)
		{
			std::memcpy(nulTerm.data(), Data, Size);
		}
		nulTerm[Size] = 0;
		cCryptoKey pubKeyPem;
		(void)pubKeyPem.ParsePublic(nulTerm.data(), nulTerm.size());
	}

	// Private key parsing with empty password and fuzzed password:
	{
		cCryptoKey privKey;
		if (privKey.ParsePrivate(Data, Size, "") == 0 && privKey.IsValid())
		{
			Byte in[32] = {};
			Byte out[512];
			(void)privKey.Decrypt(in, sizeof(in), out, sizeof(out));
		}
	}
	if (Size > 4)
	{
		AString pass(reinterpret_cast<const char *>(Data), 4);
		cCryptoKey privKeyPwd;
		(void)privKeyPwd.ParsePrivate(Data + 4, Size - 4, pass);
	}
}

void FuzzTlsHandshake(bool isClient, const uint8_t * Data, size_t Size)
{
	const auto & cfg = GetConfigs();
	cBufferedSslContext ssl(16384);
	if (ssl.Initialize(isClient ? cfg.ClientConfig : cfg.ServerConfig) != 0)
	{
		return;
	}
	if (isClient)
	{
		ssl.SetExpectedPeerName("cuberite.local");
	}

	unsigned char scratchOut[2048];
	unsigned char plainBuf[512];

	// Kick off client hello if client:
	if (isClient)
	{
		(void)ssl.Handshake();
		while (ssl.ReadOutgoing(scratchOut, sizeof(scratchOut)) > 0) {}
	}

	// Feed fuzzer bytes in chunks to simulate fragmented TCP TLS records:
	size_t offset = 0;
	const size_t chunk = (Size > 0) ? (1 + (Data[0] % 128)) : 64;
	int iterations = 0;
	while ((offset < Size) && (iterations < 64))
	{
		iterations++;
		size_t toWrite = std::min(chunk, Size - offset);
		size_t written = ssl.WriteIncoming(Data + offset, toWrite);
		offset += written;

		int hs = ssl.Handshake();
		while (ssl.ReadOutgoing(scratchOut, sizeof(scratchOut)) > 0) {}

		if (hs == 0)
		{
			(void)ssl.ReadPlain(plainBuf, sizeof(plainBuf));
			(void)ssl.WritePlain("ping", 4);
			while (ssl.ReadOutgoing(scratchOut, sizeof(scratchOut)) > 0) {}
		}
		else if ((hs != MBEDTLS_ERR_SSL_WANT_READ) && (hs != MBEDTLS_ERR_SSL_WANT_WRITE))
		{
			break;
		}
		if (written == 0)
		{
			break;
		}
	}

	(void)ssl.NotifyClose();
	while (ssl.ReadOutgoing(scratchOut, sizeof(scratchOut)) > 0) {}
}

void FuzzSymmetricAndHash(const uint8_t * Data, size_t Size)
{
	if (Size >= 32)
	{
		Byte key[16];
		Byte iv[16];
		std::memcpy(key, Data, 16);
		std::memcpy(iv, Data + 16, 16);

		const size_t msgLen = Size - 32;
		std::vector<std::byte> buf(msgLen);
		if (msgLen > 0)
		{
			std::memcpy(buf.data(), Data + 32, msgLen);
		}
		std::vector<std::byte> orig = buf;

		cAesCfb128Encryptor enc;
		cAesCfb128Decryptor dec;
		enc.Init(key, iv);
		dec.Init(key, iv);

		// Encrypt in two chunks and decrypt in one chunk to verify stream state:
		const size_t split = msgLen / 2;
		if (split > 0)
		{
			enc.ProcessData(buf.data(), split);
		}
		if (msgLen > split)
		{
			enc.ProcessData(buf.data() + split, msgLen - split);
		}
		if (msgLen > 0)
		{
			dec.ProcessData(buf.data(), msgLen);
		}
		if (buf != orig)
		{
			__builtin_trap();
		}
	}

	// SHA-1 wrapper (chunked updates, Finalize, DigestToHex, DigestToJava, Restart):
	cSha1Checksum sha;
	size_t half = Size / 2;
	if (half > 0)
	{
		sha.Update(Data, half);
	}
	if (Size > half)
	{
		sha.Update(Data + half, Size - half);
	}
	cSha1Checksum::Checksum digest{};
	sha.Finalize(digest);
	AString hex, javaHex;
	cSha1Checksum::DigestToHex(digest, hex);
	cSha1Checksum::DigestToJava(digest, javaHex);
	sha.Restart();
	sha.Update(Data, Size);
	cSha1Checksum::Checksum digest2{};
	sha.Finalize(digest2);
	if (std::memcmp(digest, digest2, sizeof(digest)) != 0)
	{
		__builtin_trap();
	}
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 1 || Size > 32768)
	{
		return 0;
	}

	const uint8_t mode = Data[0] % 5;
	const uint8_t * payload = Data + 1;
	const size_t payloadSize = Size - 1;

	switch (mode)
	{
		case 0:
			FuzzX509(payload, payloadSize);
			break;
		case 1:
			FuzzCryptoKey(payload, payloadSize);
			break;
		case 2:
			FuzzTlsHandshake(false, payload, payloadSize);
			break;
		case 3:
			FuzzTlsHandshake(true, payload, payloadSize);
			break;
		case 4:
			FuzzSymmetricAndHash(payload, payloadSize);
			break;
	}
	return 0;
}
