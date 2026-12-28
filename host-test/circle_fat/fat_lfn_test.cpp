// Host regression for stale VFAT long-name state across deleted entries.
// Usage: fat_lfn_test <image> <path-in-image>
#include <circle/fs/fat/fatfs.h>
#include <circle/device.h>
#include <circle/types.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

extern "C" void diag_uart (char c) { (void) c; }
extern "C" void assertion_failed (const char *pExpr, const char *pFile, unsigned nLine)
{
	fprintf (stderr, "assertion failed: %s (%s:%u)\n", pExpr, pFile, nLine);
	abort ();
}

class CRamDisk : public CDevice
{
public:
	explicit CRamDisk (std::vector<unsigned char> *pImage)
	: m_pImage (pImage), m_nOffset (0) {}

	int Read (void *pBuffer, size_t nCount) override
	{
		if (m_nOffset + nCount > m_pImage->size ()) return -1;
		memcpy (pBuffer, &(*m_pImage)[(size_t) m_nOffset], nCount);
		m_nOffset += nCount;
		return (int) nCount;
	}
	int Write (const void *pBuffer, size_t nCount) override
	{
		if (m_nOffset + nCount > m_pImage->size ()) return -1;
		memcpy (&(*m_pImage)[(size_t) m_nOffset], pBuffer, nCount);
		m_nOffset += nCount;
		return (int) nCount;
	}
	u64 Seek (u64 ullOffset) override
	{
		if (ullOffset > m_pImage->size ()) return (u64) -1;
		m_nOffset = (size_t) ullOffset;
		return ullOffset;
	}
	u64 GetSize (void) const override { return m_pImage->size (); }

private:
	std::vector<unsigned char> *m_pImage;
	size_t m_nOffset;
};

int main (int argc, char **argv)
{
	if (argc != 3)
	{
		fprintf (stderr, "usage: %s image path\n", argv[0]);
		return 2;
	}
	FILE *fp = fopen (argv[1], "rb");
	if (!fp) return 1;
	fseek (fp, 0, SEEK_END);
	long nSize = ftell (fp);
	fseek (fp, 0, SEEK_SET);
	std::vector<unsigned char> image ((size_t) nSize);
	bool ok = fread (image.data (), 1, image.size (), fp) == image.size ();
	fclose (fp);
	if (!ok) return 1;

	CRamDisk disk (&image);
	CFATFileSystem fs;
	if (!fs.Mount (&disk))
	{
		fprintf (stderr, "FAIL: mount\n");
		return 1;
	}
	unsigned h = fs.FileOpen (argv[2]);
	if (h == 0)
	{
		fprintf (stderr, "FAIL: FileOpen(%s)\n", argv[2]);
		return 1;
	}
	unsigned char data[16];
	unsigned n = fs.FileRead (h, data, sizeof data);
	fs.FileClose (h);
	if (n != sizeof data)
	{
		fprintf (stderr, "FAIL: read %u bytes\n", n);
		return 1;
	}
	for (unsigned i = 0; i < sizeof data; i++)
	{
		if (data[i] != (unsigned char) (i * 3 + 1))
		{
			fprintf (stderr, "FAIL: data[%u]=%u\n", i, data[i]);
			return 1;
		}
	}
	printf ("PASS: %s survives stale LFN state after a deleted entry\n", argv[2]);
	return 0;
}