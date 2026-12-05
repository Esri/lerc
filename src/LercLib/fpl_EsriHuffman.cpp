/*
Copyright 2021 - 2026 Esri

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.

A local copy of the license and additional notices are located with the
source distribution at:

http://github.com/Esri/lerc/

Analytical Raster Compression.
Original coding 2021 Yuriy Yakimenko
*/

#include "fpl_EsriHuffman.h"
#include "Huffman.h"
#include <assert.h>
#include <cstdlib>
#include <cstring>
#include <stdint.h>
#include <climits>
#include <algorithm>

USING_NAMESPACE_LERC

bool decodePackBits(const unsigned char* ptr, const size_t size, size_t expected, unsigned char** output)
{
  if (*output == nullptr)
    *output = static_cast<unsigned char*>(malloc(expected));  // max possible

  if (*output == nullptr)
    return false;

  unsigned char* out = *output;
  size_t curr = 0;

  for (size_t i = 0; i < size; )
  {
    int b = ptr[i++];  // read header byte

    if (b <= 127)
    {
      if (curr + b >= expected)
        return false;

      int b1 = b + 1;
      memcpy(&out[curr], &ptr[i], b1);
      curr += b1;
      i += b1;
    }
    else
    {
      if (curr + b - 127 >= expected)
        return false;

      int b1 = b - 127 + 1;
      memset(&out[curr], ptr[i], b1);
      curr += b1;
      i++;
    }
  }

  return (curr == expected);
}

long encodePackBits (const unsigned char *ptr, const size_t size, unsigned char **output)
{
  if (*output == nullptr)
    *output = static_cast<unsigned char*>(malloc(size * 2 + 1));  // max possible

  if (*output == nullptr)
    return -1;

  unsigned char* out = *output;

    int repeat_count = 0;

    int literal_count = 0;

    int curr = 0;

    int literal_len_pos = -1;

    for (size_t i = 0; i <= size; )
    {
        int b = (i == size) ? -1 : ptr[i];

        repeat_count = 0;

        while (i < size - 1 && b == ptr[i + 1] && repeat_count < 128)
        {
            i++;
            repeat_count++;
        }

        i++;

        // two cases:
        // repeat count = 0: increase literal_len, assign literal_pos if not set.
        // repeat count > 0 :
        //    a) if literal_len > 0, flush literal_len, then write sequence
        //    b) if literal_len = 0 then just write sequence

        if (repeat_count == 0 && b >= 0)
        {
            if (literal_len_pos < 0)
            {
                literal_len_pos = curr;
                curr++;
            }

            out[curr++] = static_cast<unsigned char>(b);

            literal_count++;

            if (literal_count == 128)
            {
                out[literal_len_pos] = static_cast<unsigned char>(literal_count - 1);
                literal_count = 0;
                literal_len_pos = -1;
            }
        }
        else
        {
            if (literal_count > 0)
            {
                out[literal_len_pos] = static_cast<unsigned char>(literal_count - 1);
                literal_len_pos = -1;
                literal_count = 0;
            }

            if (repeat_count > 0)
            {
                out[curr++] = static_cast<unsigned char>(127 + repeat_count);
                out[curr++] = static_cast<unsigned char>(b);
            }

        }

    }

    return curr;
}


long getPackBitsSize (const unsigned char *ptr, const size_t size, long * limit)
{
    int repeat_count = 0;

    int literal_count = 0;

    long curr = 0;

    int literal_len_pos = -1;

    long m_limit = *limit ? *limit : INT_MAX;

    for (size_t i = 0; i <= size; )
    {
        int b = (i == size) ? -1 : ptr[i];

        if (curr > m_limit)
            return -1;

        repeat_count = 0;

        while (i < size - 1 && b == ptr[i + 1] && repeat_count < 128)
        {
            i++;
            repeat_count++;
        }

        i++;

        // two cases:
        // repeat count = 0: increase literal_len, assign literal_pos if not set.
        // repeat count > 0 :
        //    a) if literal_len > 0, flush literal_len, then write sequence
        //    b) if literal_len = 0 then just write sequence

        if (repeat_count == 0 && b >= 0)
        {
            if (literal_len_pos < 0)
            {
                literal_len_pos = curr;
                curr++;
            }

            curr++;

            literal_count++;

            if (literal_count == 128)
            {
                literal_count = 0;
                literal_len_pos = -1;
            }
        }
        else
        {
            if (literal_count > 0)
            {
                literal_len_pos = -1;
                literal_count = 0;
            }

            if (repeat_count > 0)
            {
                curr += 2;
            }
        }
    }

    return curr;
}

enum HuffmanErrorCodes { MEMORY_ALLOC_FAIL = -1, HUFF_UNEXPECTED = -2 };

enum HuffmanFirstByte { HUFFMAN_NORMAL = 0, HUFFMAN_RLE = 1, HUFFMAN_NO_ENCODING = 2, HUFFMAN_PACKBITS = 3 };

bool ComputeHistoForHuffman(const unsigned char* data, size_t len, std::vector<int>& histo)
{
    histo.resize(256);

    memset (&histo[0], 0, histo.size() * sizeof(int));

    for (size_t i = 0; i < len; i++)
    {
        unsigned char val = data[i];

        histo[val]++;
    }

    int cnt = 0;
    for (size_t i = 0; i < 256; i++)
    {
        if (histo[i] > 0)
        {
            cnt++;
            if (cnt == 2) break;
        }
    }

    return (cnt > 1);
}

void ComputeHuffmanCodes(const unsigned char* data, size_t len, int& numBytes, std::vector<std::pair<unsigned short, unsigned int> >& codes)
{
    std::vector<int> histo;

    if (!ComputeHistoForHuffman(data, len, histo))
    {
        numBytes = -1;
        return;
    }

    int nBytes = 0;
    double avgBpp = 0;
    Huffman huffman;

    if (!huffman.ComputeCodes(histo) || !huffman.ComputeCompressedSize(histo, nBytes, avgBpp))
      nBytes = 0;

    if (nBytes > 0)
    {
        codes = huffman.GetCodes() ;
    }

    numBytes = nBytes;
}

int fpl_EsriHuffman::getCompressedSize (const signed char *input, size_t input_len)
{
    int numBytes = 0;
    std::vector<std::pair<unsigned short, unsigned int> > m_huffmanCodes;

    ComputeHuffmanCodes (reinterpret_cast<const unsigned char*>(input), input_len, numBytes, m_huffmanCodes);

    if (numBytes < 0) return 6;

    if (numBytes == 0) return 0;

    if (numBytes > static_cast<int>(input_len))
        return static_cast<int>(input_len) + 1;

    return numBytes + 1;
}

//////////////////////////////////////////////////////////////////////////////////
//  outputs size of encoded buffer.
//  input: byte array, its length;
//  output buffer, its length. If output len isn't sufficient, returns 0.
//////////////////////////////////////////////////////////////////////////////////

int fpl_EsriHuffman::EncodeHuffman (const signed char *input, size_t input_len, unsigned char ** ppByte, bool use_rle)
{
    int numBytes = 0;
    std::vector<std::pair<unsigned short, unsigned int> > m_huffmanCodes;

    ComputeHuffmanCodes(reinterpret_cast<const unsigned char*>(input), input_len, numBytes, m_huffmanCodes);

    if (numBytes == -1)
    {
        // there's only one value in entire block (probably zeroes)
        // encode as 6 bytes:
        // byte 1 RLE flag
        // byte 2 repeating value
        // bytes 3-6 repeat count (32-bit unsigned int).
        *ppByte = static_cast<unsigned char*>(calloc (6, 1));
        if (*ppByte == nullptr)
            return MEMORY_ALLOC_FAIL;

        unsigned char *ptr = *ppByte;

        ptr[0] = HUFFMAN_RLE; // RLE flag
        ptr[1] = input[0];

        assert(input_len <= 0xffffffff);

        uint32_t len = static_cast<uint32_t>(input_len);

        memcpy(ptr + 2, &len, 4);

        return 6;
    }

    if (numBytes == 0)
    {
        return HUFF_UNEXPECTED;
    }

    if (use_rle)
    {
        long limit = (std::min)(numBytes, static_cast<int>(input_len));

        long rle_len = getPackBitsSize(reinterpret_cast<const unsigned char*>(input), input_len, &limit);
        if (rle_len > 0 && (rle_len < numBytes) && (rle_len < static_cast<long>(input_len)))
        {
            *ppByte = static_cast<unsigned char*>(malloc(rle_len + 1));
            if (*ppByte == nullptr)
              return MEMORY_ALLOC_FAIL;

            unsigned char * originalPtr = *ppByte ;
            originalPtr[0] = HUFFMAN_PACKBITS;

            unsigned char *packed = originalPtr + 1;
            encodePackBits (reinterpret_cast<const unsigned char*>(input), input_len, &packed);

            return rle_len + 1;
        }
    }

    if (numBytes >= static_cast<int>(input_len)) // huffman will take more space than uncompressed. Don't encode.
    {
        *ppByte = static_cast<unsigned char*>(malloc(input_len + 1));
        if (*ppByte == nullptr)
          return MEMORY_ALLOC_FAIL;

        unsigned char * originalPtr = *ppByte ;
        originalPtr[0] = HUFFMAN_NO_ENCODING; // as is flag
        memcpy (originalPtr + 1, input, input_len);

        return static_cast<int>(input_len) + 1;
    }

    *ppByte = static_cast<unsigned char*>(malloc(numBytes + 1));

    if (*ppByte == nullptr)
      return MEMORY_ALLOC_FAIL;

    unsigned char * originalPtr = *ppByte ;

    originalPtr[0] = HUFFMAN_NORMAL; // normal "huffman flag"

    *ppByte = originalPtr + 1;

    Huffman huffman;

    if (!huffman.SetCodes(m_huffmanCodes) || !huffman.WriteCodeTable(ppByte, 5))    // header and code table
    {
        free (originalPtr);
        *ppByte = nullptr;
        return HUFF_UNEXPECTED;
    }

    int bitPos = 0;
    int offset = 0;
    const unsigned char *data = reinterpret_cast<const unsigned char*>(input);

    for (size_t m = 0; m < input_len; m++)
    {
        unsigned char val = data[m];

        // bit stuff the huffman code for this val
        int kBin = offset + static_cast<int>(val);
        int len = m_huffmanCodes[kBin].first;
        if (len <= 0)
        {
            free (originalPtr);
            *ppByte = nullptr;
            return HUFF_UNEXPECTED;
        }

        unsigned int code = m_huffmanCodes[kBin].second;

        if (!Huffman::PushValue(ppByte, bitPos, code, len))
        {
          free(originalPtr);
          *ppByte = nullptr;
          return HUFF_UNEXPECTED;
        }
    }

    size_t numUInts = (bitPos > 0 ? 1 : 0) + 1;    // add one more as the decode LUT can read ahead
    *ppByte += numUInts * sizeof(unsigned int);

    int ret = static_cast<int>(*ppByte - originalPtr);

    *ppByte = originalPtr;

    return ret;
}

bool fpl_EsriHuffman::DecodeHuffman(const unsigned char* inBytes, const size_t inCount, size_t expected_output_size, unsigned char** output)
{
  const unsigned char* ppByte = inBytes;

  if (!ppByte || inCount < 1)
    return false;

  if (ppByte[0] == HUFFMAN_RLE)  // RLE flag
  {
    if (inCount < 6)
      return false;

    unsigned char s = ppByte[1];
    uint32_t rle_size = 0;

    memcpy(&rle_size, ppByte + 2, 4);

    if (rle_size != expected_output_size)
      return false;

    unsigned char* data = static_cast<unsigned char*>(malloc(expected_output_size));
    *output = data;
    if (!data)
      return false;

    memset(data, s, expected_output_size);
    return true;
  }

  if (ppByte[0] == HUFFMAN_NO_ENCODING)  // "as is flag"
  {
    if (inCount < 1 + expected_output_size)
      return false;

    unsigned char* data = static_cast<unsigned char*>(malloc(expected_output_size));
    *output = data;
    if (!data)
      return false;

    memcpy(data, ppByte + 1, expected_output_size);
    return true;
  }

  if (ppByte[0] == HUFFMAN_PACKBITS)
  {
    unsigned char* unpacked = nullptr;
    bool rv = decodePackBits(ppByte + 1, inCount - 1, expected_output_size, &unpacked);
    *output = unpacked;
    if (!unpacked)
      return false;
    return rv;
  }

  assert(ppByte[0] == HUFFMAN_NORMAL);  // "normal" huffman flag.

  ppByte++;
  size_t nBytesRemainingLoc = inCount - 1;

  Huffman huffman;
  if (!huffman.ReadCodeTable(&ppByte, nBytesRemainingLoc, 5))  // header and code table
    return false;

  int numBitsLUT(0);
  if (!huffman.BuildTreeFromCodes(numBitsLUT))
    return false;

  unsigned char* data = static_cast<unsigned char*>(malloc(expected_output_size));
  *output = data;
  if (!data)
    return false;

  int bitPos(0);
  for (size_t m = 0; m < expected_output_size; m++)
  {
    int val(0);
    if (!huffman.DecodeOneValue(&ppByte, nBytesRemainingLoc, bitPos, numBitsLUT, val))
      return false;

    data[m] = static_cast<unsigned char>(val);
  }

  return true;
}
