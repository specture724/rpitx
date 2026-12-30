/*MIT License

Copyright (c) 2016 Galen Alderson

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

Fork and modification for rpitx (c)(F5OEO 2018)

** 11.09.2019 : Added Numeric Pager support by cuddlycheetah (github.com/cuddlycheetah)
** 14.10.2019 : Added Repeating Transmission + Single Preamble Mode

*/
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <iostream>
#include <vector>
#include <unistd.h>
#include <librpitx/librpitx.h>
#include "../finish_sender.h"

#define PROGRAM_VERSION "0.3"
//Check out main() at the bottom of the file
//You can modify MIN_DELAY and MAX_DELAY to fit your needs.

//Check out https://en.wikipedia.org/wiki/POCSAG
//Also see http://www.itu.int/dms_pubrec/itu-r/rec/m/R-REC-M.584-2-199711-I!!PDF-E.pdf
//They'll be handy when trying to understand this stuff.

//The sync word exists at the start of every batch.
//A batch is 16 words, so a sync word occurs every 16 data words.
#define SYNC 0x7CD215D8

//The idle word is used as padding before the address word, and at the end
//of a message to indicate that the message is finished. Interestingly, the
//idle word does not have a valid CRC code, while the sync word does.
#define IDLE 0x7A89C197

//One frame consists of a pair of two words
#define FRAME_SIZE 2

//One batch consists of 8 frames, or 16 words
#define BATCH_SIZE 16

//The preamble comes before a message, and is a series of alternating
//1,0,1,0... bits, for at least 576 bits. It exists to allow the receiver
//to synchronize with the transmitter
#define PREAMBLE_LENGTH 576

//These bits appear as the first bit of a word, 0 for an address word and
//one for a data word
#define FLAG_ADDRESS 0x000000
#define FLAG_MESSAGE 0x100000

//The last two bits of an address word's data represent the data type
//0x3 for text, and 0x0 for numeric.
#define FLAG_TEXT_DATA 0x3
#define FLAG_NUMERIC_DATA 0x0

//Each data word can contain 20 bits of text information. Each character is
//7 bits wide, ASCII encoded. The bit order of the characters is reversed from
//the normal bit order; the most significant bit of a word corresponds to the
//least significant bit of a character it is encoding. The characters are split
//across the words of a message to ensure maximal usage of all bits.
#define TEXT_BITS_PER_WORD 20

//As mentioned above, characters are 7 bit ASCII encoded
#define TEXT_BITS_PER_CHAR 7

#define NUMERIC_BITS_PER_WORD 20
#define NUMERIC_BITS_PER_DIGIT 4

//Length of CRC codes in bits
#define CRC_BITS 10

//The CRC generator polynomial
#define CRC_GENERATOR 0b11101101001

/**
 * Calculate the CRC error checking code for the given word.
 * Messages use a 10 bit CRC computed from the 21 data bits.
 * This is calculated through a binary polynomial long division, returning
 * the remainder.
 * See https://en.wikipedia.org/wiki/Cyclic_redundancy_check#Computation
 * for more information.
 */
uint32_t crc(uint32_t inputMsg)
{
    //Align MSB of denominatorerator with MSB of message
    uint32_t denominator = CRC_GENERATOR << 20;

    //Message is right-padded with zeroes to the message length + crc length
    uint32_t msg = inputMsg << CRC_BITS;

    //We iterate until denominator has been right-shifted back to it's original value.
    for (int column = 0; column <= 20; column++)
    {
        //Bit for the column we're aligned to
        int msgBit = (msg >> (30 - column)) & 1;

        //If the current bit is zero, we don't modify the message this iteration
        if (msgBit != 0)
        {
            //While we would normally subtract in long division, we XOR here.
            msg ^= denominator;
        }

        //Shift the denominator over to align with the next column
        denominator >>= 1;
    }

    //At this point 'msg' contains the CRC value we've calculated
    return msg & 0x3FF;
}

/**
 * Calculates the even parity bit for a message.
 * If the number of bits in the message is even, return 0, else return 1.
 */
uint32_t parity(uint32_t x)
{
    //Our parity bit
    uint32_t p = 0;

    //We xor p with each bit of the input value. This works because
    //xoring two one-bits will cancel out and leave a zero bit.  Thus
    //xoring any even number of one bits will result in zero, and xoring
    //any odd number of one bits will result in one.
    for (int i = 0; i < 32; i++)
    {
        p ^= (x & 1);
        x >>= 1;
    }
    return p;
}

/**
 * Encodes a 21-bit message by calculating and adding a CRC code and parity bit.
 */
uint32_t encodeCodeword(uint32_t msg)
{
    uint32_t fullCRC = (msg << CRC_BITS) | crc(msg);
    uint32_t p = parity(fullCRC);
    return (fullCRC << 1) | p;
}

/**
 * ASCII encode a null-terminated string as a series of codewords, written
 * to (*out). Returns the number of codewords written. Caller should ensure
 * that enough memory is allocated in (*out) to contain the message
 *
 * initial_offset indicates which word in the current batch the function is
 * beginning at, so that it can insert SYNC words at appropriate locations.
 */
uint32_t encodeASCII(uint32_t initial_offset, char *str, uint32_t *out)
{
    //Number of words written to *out
    uint32_t numWordsWritten = 0;

    //Data for the current word we're writing
    uint32_t currentWord = 0;

    //Nnumber of bits we've written so far to the current word
    uint32_t currentNumBits = 0;

    //Position of current word in the current batch
    uint32_t wordPosition = initial_offset;

    while (*str != 0)
    {
        unsigned char c = *str;
        str++;
        //Encode the character bits backwards
        for (int i = 0; i < TEXT_BITS_PER_CHAR; i++)
        {
            currentWord <<= 1;
            currentWord |= (c >> i) & 1;
            currentNumBits++;
            if (currentNumBits == TEXT_BITS_PER_WORD)
            {
                //Add the MESSAGE flag to our current word and encode it.
                *out = encodeCodeword(currentWord | FLAG_MESSAGE);
                out++;
                currentWord = 0;
                currentNumBits = 0;
                numWordsWritten++;

                wordPosition++;
                if (wordPosition == BATCH_SIZE)
                {
                    //We've filled a full batch, time to insert a SYNC word
                    //and start a new one.
                    *out = SYNC;
                    out++;
                    numWordsWritten++;
                    wordPosition = 0;
                }
            }
        }
    }

    //Write remainder of message
    if (currentNumBits > 0)
    {
        //Pad out the word to 20 bits with zeroes
        currentWord <<= 20 - currentNumBits;
        *out = encodeCodeword(currentWord | FLAG_MESSAGE);
        out++;
        numWordsWritten++;

        wordPosition++;
        if (wordPosition == BATCH_SIZE)
        {
            //We've filled a full batch, time to insert a SYNC word
            //and start a new one.
            *out = SYNC;
            out++;
            numWordsWritten++;
            wordPosition = 0;
        }
    }

    return numWordsWritten;
}

// Char Translationtable
static const char mirrorTab[] = {0x00, 0x08, 0x04, 0x0c, 0x02, 0x0a, 0x06, 0x0e, 0x01, 0x09};
char encodeDigit(char ch)
{
    if (ch >= '0' && ch <= '9')
        return mirrorTab[ch - '0'];

    switch (ch)
    {
    case ' ':
        return 0x03;

    case 'u':
    case 'U':
        return 0x0d;

    case '-':
    case '_':
        return 0x0b;

    case '(':
    case '[':
        return 0x0f;

    case ')':
    case ']':
        return 0x07;
    }

    return 0x05;
}

uint32_t encodeNumeric(uint32_t initial_offset, char *str, uint32_t *out)
{
    uint32_t *start = out;
    while (*str)
    {
        // 查表结果已按发送顺序排列，末尾用空格填充。
        uint32_t word = 0;
        for (int bits = 0; bits < NUMERIC_BITS_PER_WORD; bits += NUMERIC_BITS_PER_DIGIT)
            word = (word << NUMERIC_BITS_PER_DIGIT) | encodeDigit(*str ? *str++ : ' ');
        *out++ = encodeCodeword(word | FLAG_MESSAGE);
        if (++initial_offset == BATCH_SIZE)
        {
            *out++ = SYNC;
            initial_offset = 0;
        }
    }
    return out - start;
}

/**
 * An address of 21 bits, but only 18 of those bits are encoded in the address
 * word itself. The remaining 3 bits are derived from which frame in the batch
 * is the address word. This calculates the number of words (not frames!)
 * which must precede the address word so that it is in the right spot. These
 * words will be filled with the idle value.
 */
int addressOffset(int address)
{
    return (address & 0x7) * FRAME_SIZE;
}

/**
 * Encode a full text POCSAG transmission addressed to (address).
 * (*message) is a null terminated C string.
 * (*out) is the destination to which the transmission will be written.
 */
bool numeric = false;
void encodeTransmission(int repeatIndex, int address, int fb, char *message, uint32_t *out)
{

    //Encode preamble
    //Alternating 1,0,1,0 bits for 576 bits, used for receiver to synchronize
    //with transmitter
    if (repeatIndex == 0)
        for (int i = 0; i < PREAMBLE_LENGTH / 32; i++)
        {
            *out = 0xAAAAAAAA;
            out++;
        }

    uint32_t *start = out;

    //Sync
    *out = SYNC;
    out++;

    //Write out padding before adderss word
    int prefixLength = addressOffset(address);
    for (int i = 0; i < prefixLength; i++)
    {
        *out = IDLE;
        out++;
    }

    //Write address word.
    //The last two bits of word's data contain the message type (function bits)
    //The 3 least significant bits are dropped, as those are encoded by the
    //word's location.
    *out = encodeCodeword(((address >> 3) << 2) | fb);
    out++;

    //Encode the message itself
    if (numeric == true)
    {
        out += encodeNumeric(addressOffset(address) + 1, message, out);
    }
    else
    {
        out += encodeASCII(addressOffset(address) + 1, message, out);
    }

    //Finally, write an IDLE word indicating the end of the message
    *out = IDLE;
    out++;

    //Pad out the last batch with IDLE to write multiple of BATCH_SIZE + 1
    //words (+ 1 is there because of the SYNC words)
    size_t written = out - start;
    size_t padding = (BATCH_SIZE + 1 - written % (BATCH_SIZE + 1)) % (BATCH_SIZE + 1);
    for (size_t i = 0; i < padding; i++)
    {
        *out = IDLE;
        out++;
    }
}

/**
 * Calculates the length in words of a text POCSAG message, given the address
 * and the number of characters to be transmitted.
 */
size_t textMessageLength(int repeatIndex, int address, int numChars)
{
    size_t numWords = 0;

    //Padding before address word.
    numWords += addressOffset(address);

    //Address word itself
    numWords++;

    //numChars * 7 bits per character / 20 bits per word, rounding up
    numWords += (numChars * TEXT_BITS_PER_CHAR + (TEXT_BITS_PER_WORD - 1)) / TEXT_BITS_PER_WORD;

    //Idle word representing end of message
    numWords++;

    //Pad out last batch with idles
    numWords += (BATCH_SIZE - numWords % BATCH_SIZE) % BATCH_SIZE;

    //Batches consist of 16 words each and are preceded by a sync word.
    //So we add one word for every 16 message words
    numWords += numWords / BATCH_SIZE;

    //Preamble of 576 alternating 1,0,1,0 bits before the message
    //Even though this comes first, we add it to the length last so it
    //doesn't affect the other word-based calculations
    if (repeatIndex == 0)
        numWords += PREAMBLE_LENGTH / 32;

    return numWords;
}

/**
 * Calculates the length in words of a numeric POCSAG message, given the address
 * and the number of characters to be transmitted.
 */
size_t numericMessageLength(int repeatIndex, int address, int numChars)
{
    size_t numWords = 0;

    //Padding before address word.
    numWords += addressOffset(address);

    //Address word itself
    numWords++;

    //numChars * 7 bits per character / 20 bits per word, rounding up
    numWords += (numChars * NUMERIC_BITS_PER_DIGIT + (NUMERIC_BITS_PER_WORD - 1)) / NUMERIC_BITS_PER_WORD;

    //Idle word representing end of message
    numWords++;

    //Pad out last batch with idles
    numWords += (BATCH_SIZE - numWords % BATCH_SIZE) % BATCH_SIZE;

    //Batches consist of 16 words each and are preceded by a sync word.
    //So we add one word for every 16 message words
    numWords += numWords / BATCH_SIZE;

    //Preamble of 576 alternating 1,0,1,0 bits before the message
    //Even though this comes first, we add it to the length last so it
    //doesn't affect the other word-based calculations
    if (repeatIndex == 0)
        numWords += PREAMBLE_LENGTH / 32;

    return numWords;
}

int SendFsk(uint64_t Freq, bool Inverted, int SR, bool debug, const uint32_t *Message, int Size, bool symbolsOnly)
{

    float Deviation = 4500;
    int FiFoSize = 12000;
    if (debug)
        fprintf(stderr, "Fifo Size = %d, Size = %d, Baud rate = %d\n", FiFoSize, Size, SR);
    if ((!symbolsOnly && Freq <= 4500) || !Message || Size <= 0 || Size > INT32_MAX/32) return 1;

    unsigned char *TabSymbol = (unsigned char *)malloc(Size * 32);
    if (!TabSymbol) return 1;
    int Sym = 0;

    for (int i = 0; i < Size; i++)
    {
        uint32_t word = Inverted ? Message[i] : ~Message[i];
        for (int j = 31; j >= 0; j--)
        {
            TabSymbol[Sym] = (word >> j) & 0x1;
            if (debug)
            {
                fprintf(stderr, "%x", TabSymbol[Sym]);
                if (j == 16)
                    fprintf(stderr, " ");
            }
            Sym++;
        }
        if (debug)
            fprintf(stderr, "\n");
    }
    if (debug)
        fprintf(stderr, "Symbols=%d\n", Sym);
    // 直接输出发送器使用的符号，跳过硬件初始化。
    if (symbolsOnly) {
        bool ok = fwrite(TabSymbol, 1, Sym, stdout) == (size_t)Sym && fflush(stdout) == 0;
        free(TabSymbol);
        return !ok;
    }
    dbg_setlevel(1);
    fskbasesender *fsktest = NewFskBurst(Freq - 4500, SR, Deviation * 2, 14, FiFoSize, 1, 0.0);
    if (fsktest->ok()) fsktest->SetSymbols(TabSymbol, Sym);
    free(TabSymbol);

    /*for(i=0;i<FiFoSize;i++)
		{
			TabSymbol[i]=1;
		}	
		fsktest->SetSymbols(TabSymbol,FiFoSize);
		sleep(1);*/

    return finish_sender(fsktest);
}

void print_usage(void)
{

    fprintf(stderr,
            "\npocsag -%s\n\
Usage:\npocsag  [-f Frequency] [-i] [-r Rate]\n\
-f float      central frequency Hz(50 kHz to 1500 MHz),\n\
-r int        baud rate (512, 1200 or 2400. Default 1200 bps),\n\
-S            write raw symbols (one byte 0 or 1 each) to stdout, no hardware,\n\
-b int        function bits (0-3. Default 3 for text, 0 for numeric),\n\
-n            use numeric messages,\n\
-t int        repeat messages X times (Default 4)\n\
-i            invert the modulation polarity,\n\
-d            debug,\n\
-?            help (this help).\n\
\n",
            PROGRAM_VERSION);

} /* end function print_usage */

int main(int argc, char *argv[]) {
    // 每行格式为地址、可选功能字母、冒号和消息。
    int a;
    int anyargs = 1;
    uint64_t SetFrequency = 466230000L;
    int SetRate = 1200;
    int SetFunctionBits = -1;
    bool symbolsOnly = false;
    int REPEAT_COUNT = 4;
    bool SetInverted = false;
    bool debug = false;
    while (1) {
        a = getopt(argc, argv, "Sb:dnf:ir:t:");

        if (a == -1) {
            if (anyargs)
                break;
            else
                a = 'h'; //print usage and exit
        }
        anyargs = 1;

        switch (a) {
            case 'S':
                symbolsOnly = true;
            break;
            case 'n': // Numeric messages
                numeric = true;
            break;
            case 't':
                if (!*optarg || strspn(optarg, "0123456789") != strlen(optarg) ||
                    strtol(optarg, nullptr, 10) > INT32_MAX / 32 / (BATCH_SIZE + 1))
                    return 1;
                REPEAT_COUNT = atoi(optarg);
                if (!REPEAT_COUNT) return 1;
            break;
            case 'd': // Debug
                debug = true;
            break;

            case 'f': // Frequency
            {
                char *end;
                double hz = strtod(optarg, &end);
                if (*end || !(hz >= 4501 && hz <= 1.6e9 - 4500)) return 1;
                SetFrequency = static_cast<uint64_t>(hz);
            }
            break;

            case 'b': // Function bits
                if (strlen(optarg) != 1 || *optarg < '0' || *optarg > '3')
                {
                    fprintf(stderr, "Invalid function bits!");
                    print_usage();
                    exit(1);
                }
                SetFunctionBits = *optarg - '0';
            break;
            case 'r': // Baud rate
                if (strlen(optarg) > 4 || strspn(optarg, "0123456789") != strlen(optarg)) return 1;
                SetRate = atoi(optarg);
                switch (SetRate) {
                    case 512:
                    case 1200:
                    case 2400:
                        break;
                    default:
                        fprintf(stderr, "Invalid baud rate!");
                        print_usage();
                        exit(1);
                }
            break;
            case 'i': // Invert the modulation polarity
                SetInverted = true;
            break;

            default:
                print_usage();
                exit(1);
            break;
        }
    }
    if (SetFunctionBits < 0)
        SetFunctionBits = numeric ? FLAG_NUMERIC_DATA : FLAG_TEXT_DATA;
    char line[65536];
    int msgIndex = 0;
    std::vector<uint32_t> completeTransmission;
    while (std::cin.getline(line, sizeof(line))) {
        size_t length = std::cin.gcount() - !std::cin.eof();
        if (strlen(line) != length || line[0] < '0' || line[0] > '9') return 1;
        if (line[length - 1] == '\r') line[--length] = 0;
        char *endptr;
        long address = strtol(line, &endptr, 10);
        if (address > 0x1fffff) return 1;
        int function = SetFunctionBits;
        if (*endptr >= 'a' && *endptr <= 'd') function = *endptr++ - 'a';
        else if (*endptr >= 'A' && *endptr <= 'D') function = *endptr++ - 'A';
        if (*endptr != ':' || !endptr[1]) return 1;
        char *message = endptr + 1;
        size_t chars = strlen(message);
        for (size_t i = 0; i < chars; ++i) {
            if ((unsigned char)message[i] > 127 ||
                (numeric && !strchr("0123456789 uU-_()[]", message[i]))) return 1;
        }

        for (int x = 0; x < REPEAT_COUNT; x++) {
            size_t messageLength = numeric
                                       ? numericMessageLength(msgIndex, address, chars)
                                       : textMessageLength(msgIndex, address, chars);

            size_t completeLength = completeTransmission.size();
            if (messageLength > INT32_MAX/32 - completeLength) return 1;
            if (debug) fprintf(stderr, "DEBUG DATA = I=%d T=%zu L=%zu\n", msgIndex, completeLength, messageLength);
            completeTransmission.resize(completeLength + messageLength);
            encodeTransmission(msgIndex, address, function, message, completeTransmission.data() + completeLength);
            msgIndex++;
        }
    }
    if (!std::cin.eof() || std::cin.bad()) return 1;
    return SendFsk(SetFrequency, SetInverted, SetRate, debug, completeTransmission.data(),
                   completeTransmission.size(), symbolsOnly);
}
