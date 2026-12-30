#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <cctype>
#include <regex>
#include <sstream>
#include <signal.h>
#include <unistd.h>

#include "ft8_lib/common/wave.h"
#include "ft8_lib/ft8/pack.h"
#include "ft8_lib/ft8/encode.h"
#include "ft8_lib/ft8/constants.h"

#include <librpitx/librpitx.h>
#include "../finish_sender.h"

volatile sig_atomic_t running=1;

#define PROGRAM_VERSION "0.1"

void usage() {
    fprintf(stderr,\
"\npift8 -%s\n\
Usage:\npift8  [-m Message][-f Frequency][-p ppm][-o offset][-s slot][-r] [-S] [-h] \n\
-m basic callsign exchange, hex telemetry or free text (up to 13 characters)\n\
-S print symbols only and exit without radio access\n\
-f float      frequency carrier Hz(50 kHz to 1500 MHz),\n\
-p set clock ppm instead of ntp adjust\n\
-o set frequency offset(0-2500Hz) default:1240\n\
-s set time slot to transmit 0 or 1 (2 is always)\n\
-r repeat (every 15s)\n\
-h            help (this help).\n\
Example : sudo pift8 -m \"CQ CA0ALL JN06\" -f 14.074e6\n\
\n",\
PROGRAM_VERSION);
}


static void
terminate(int num)
{
    running=false;
   
}

void wait_every(
  int seconds, int slot
) {
  time_t t;
  struct tm* ptm;
  for(;running;){
    time(&t);
    ptm = gmtime(&t);
    if( ((ptm->tm_sec) % seconds)==slot ) break;
    usleep(1000);
  }
  //usleep(400000); // wait another second
}

static bool pack_message(const char *input, uint8_t *packed) {
    std::istringstream words(input);
    std::string msg, word;
    while (words >> word) {
        if (!msg.empty()) msg += ' ';
        for (unsigned char c : word) msg += std::toupper(c);
    }
    if (msg.empty()) return false;

    // 库会把无法识别的消息截成自由文本，先检查返回的消息类型。
    if (ft8::pack77(msg.c_str(), packed) < 0) return false;
    unsigned type = (packed[9] >> 3) & 7;
    if (type == 4) return true;
    if (type == 1 || type == 2) {
        // 定向呼叫中的限定词与 CQ 共用一个呼号字段。
        auto first = msg.find(' ');
        if (msg.compare(0, 3, "CQ ") == 0) {
            auto end = msg.find(' ', 3);
            if (end != std::string::npos &&
                std::regex_match(msg.substr(3, end-3), std::regex("[A-Z]{1,4}|[0-9]{3}")))
                first = end;
        }
        auto second = msg.find(' ', first + 1);
        if (second == std::string::npos) return true;
        std::string field = msg.substr(second + 1);
        bool cq = msg.compare(0, 3, "CQ ") == 0;
        if (field == "RRR" || field == "73") return !cq;

        // WSJT-X 优先把 RR73 当作网格。R 加空格表示确认网格。
        unsigned value;
        if (std::regex_match(field, std::regex("(R )?[A-R]{2}[0-9]{2}"))) {
            bool ack = field.size() == 6;
            if (cq && ack) return false;
            if (ack) field.erase(0, 2);
            value = ((field[0] - 'A') * 18 + field[1] - 'A') * 100
                    + std::stoi(field.substr(2));
            if (ack) value |= 0x8000;
        } else if (!cq && std::regex_match(field, std::regex("R?[+-][0-9]{2}"))) {
            bool ack = field[0] == 'R';
            int db = std::stoi(field.substr(ack ? 1 : 0));
            if (db < -50 || db > 50) return false;
            // -50 至 -31 使用扩展报告编号，避免与结束语重叠。
            value = 32400 + 35 + db + (db < -30 ? 101 : 0);
            if (ack) value |= 0x8000;
        } else {
            return false;
        }
        // 只替换两个呼号之后的确认位和 15 位网格或报告。
        packed[7] = (packed[7] & 0xc0) | (value >> 10);
        packed[8] = value >> 2;
        packed[9] = (value << 6) | (packed[9] & 0x38);
        return true;
    }

    // 纯十六进制按遥测处理。自由文本右对齐，前导空格的值为零。
    const char *hex = "0123456789ABCDEF";
    bool telemetry = msg.find_first_not_of(hex) == std::string::npos;
    if (msg.size() > (telemetry ? 18u : 13u)) return false;
    const char *alphabet = telemetry ? hex : " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-./?";
    unsigned base = strlen(alphabet);
    memset(packed, 0, ft8::K_BYTES);
    for (char c : msg) {
        const char *digit = strchr(alphabet, c);
        if (!digit) return false;
        // 71 位数左对齐到九个字节，最低位留给消息类型。
        unsigned carry = 2 * (digit - alphabet);
        for (int i = 8; i >= 0; --i) {
            carry += packed[i] * base;
            packed[i] = carry & 255;
            carry >>= 8;
        }
        if (carry) return false;
    }
    if (telemetry) {
        packed[8] |= 1;
        packed[9] = 0x40; // n3 = 5
    }
    return true;
}

int main(int argc, char **argv) {
    
   
    int a;
	int anyargs = 0;

    double frequency=14.07e6;
    float ppm=0;
    bool ppm_set=false;
    char *end;
    const char *message="CQ";
    bool repeat=false;
    bool symbols_only=false;
    int slot=0;
    float offset=1240;
    float RampRatio=0;
    while(1)
	{
		a = getopt(argc, argv, "m:f:p:hrSo:s:e:");
	
		if(a == -1) 
		{
			if(anyargs) break;
			else a='h'; //print usage and exit
		}
		anyargs = 1;	

		switch(a)
		{

        case 'S':
            symbols_only = true;
            break;
        case 'm': // message
			message = optarg;
            fprintf(stderr,"Message %s\n ",message);
			break;
		    
		case 'f': // Frequency
			frequency = strtod(optarg, &end);
			if (end == optarg || *end) return 1;
			break;
		
		case 'p': //ppm
			ppm=strtof(optarg, &end);
			if (end == optarg || *end || !(std::fabs(ppm) <= 500000)) return 1;
			ppm_set = true;
			break;	
		case 'h': // help
			usage();
			exit(1);
			break;
        case 'r': // repeat
			repeat=true;
			break;
        case 's': // time slot
			if (strlen(optarg) != 1 || *optarg < '0' || *optarg > '2') return 1;
			slot=*optarg - '0';
            fprintf(stderr,"slot=%d\n",slot);
			break;
        case 'o': // frequency offset
			offset=strtof(optarg, &end);
			if (end == optarg || *end) return 1;
			break;
        case 'e': // Ramp Ratio (0..1)
			RampRatio=strtof(optarg, &end);
			if (end == optarg || *end || !(RampRatio >= 0 && RampRatio <= 1)) return 1;
			break;            
		case -1:
        	break;
		case '?':
			if (isprint(optopt) )
 			{
 				fprintf(stderr, "pift8: unknown option `-%c'.\n", optopt);
 			}
			else
			{
				fprintf(stderr, "pift8: unknown option character `\\x%x'.\n", optopt);
			}
			usage();

			exit(1);
			break;			
		default:
			usage();
			exit(1);
			break;
		}/* end switch a */
	}/* end while getopt() */
    
    if (!(frequency >= 1 && frequency + offset <= 1.6e9 && offset >= 0 &&
          offset <= 2500 && slot >= 0 && slot <= 2)) return 1;
    uint8_t packed[ft8::K_BYTES] = {};
    if (!pack_message(message, packed)) {
        fprintf(stderr, "Cannot parse message!\n");
        return -2;
    }

    printf("Packed data: ");
    for (int j = 0; j < 10; ++j) {
        printf("%02x ", packed[j]);
    }
    printf("\n");

    // 离线输出和发射共用同一组符号。
    uint8_t tones[ft8::NN];
    ft8::genft8(packed, tones);

    printf("FSK tones: ");
    for (int j = 0; j < ft8::NN; ++j) {
        printf("%d", tones[j]);
    }
    printf("\n");

    // 离线检查到此结束，不初始化发射器。
    if (symbols_only) return 0;

    for (int i : {SIGINT, SIGTERM, SIGHUP}) {
        struct sigaction sa;

        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = terminate;
        sigaction(i, &sa, NULL);
    }

    
    int Upsample=100;
    int FifoSize=ft8::NN;
    float Deviation=6.25;
    dbg_setlevel(1);

    fskbasesender *fsk = NewFskBurst(frequency+offset, 6.25, Deviation, 14, FifoSize,Upsample,RampRatio);
    if (!fsk->ok()) return finish_sender(fsk);
    if(ppm_set)
    {	//ppm is set else use ntp
			fsk->Setppm(ppm);
            fsk->SetCenterFrequency(frequency + offset,50);
    }    
	//padgpio pad;
	//pad.setlevel(7);// Set max power

    fprintf(stderr,"Wait next slot\n");
    if(slot<2)
        wait_every(30,slot*15);
    else
        wait_every(15,0);
    do
    {
        if(!running) break;
        fprintf(stderr,"Tx!\n");
        fsk->SetSymbols(tones, ft8::NN);
        if (!fsk->ok()) break;
        fprintf(stderr,"End of Tx\n");
        if(repeat)
        {
            fprintf(stderr,"Wait next slot\n");
            if(slot<2)
             wait_every(30,slot*15);
            else
              wait_every(15,0);
        }    
    }  while(repeat&&running);  
    return finish_sender(fsk);
}
