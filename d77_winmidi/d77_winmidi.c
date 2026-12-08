/**
 *
 *  Copyright (C) 2022-2026 Roman Pauer
 *
 *  Permission is hereby granted, free of charge, to any person obtaining a copy of
 *  this software and associated documentation files (the "Software"), to deal in
 *  the Software without restriction, including without limitation the rights to
 *  use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
 *  of the Software, and to permit persons to whom the Software is furnished to do
 *  so, subject to the following conditions:
 *
 *  The above copyright notice and this permission notice shall be included in all
 *  copies or substantial portions of the Software.
 *
 *  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 *  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 *  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 *  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 *  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 *  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 *  SOFTWARE.
 *
 */

#if defined(UNICODE) && !defined(_UNICODE)
    #define _UNICODE UNICODE
#elif defined(_UNICODE) && !defined(UNICODE)
    #define UNICODE _UNICODE
#endif

#include <windows.h>
#include <tchar.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <process.h>
#include <conio.h>
#include <dsound.h>
#include "windows-wasapi.h"
#include "websynth.h"

#if defined(__GNUC__)
    #define INLINE __inline__
    #define NOINLINE __attribute__ ((__noinline__))
#elif defined(_MSC_VER)
    #define INLINE __inline
    #if (_MSC_VER >= 1300)
        #define NOINLINE __declspec(noinline)
    #else
        #define NOINLINE
    #endif
#else
    #define INLINE inline
    #define NOINLINE
#endif

#if !defined(LOAD_LIBRARY_SEARCH_SYSTEM32)
    #define LOAD_LIBRARY_SEARCH_SYSTEM32 0x800
#endif

#if !defined(HWND_MESSAGE)
    #define HWND_MESSAGE ((HWND)(-3))
#endif

#ifdef __cplusplus
#define REF(x) x
#else
#define REF(x) &(x)
#endif


#define SYSEX_BUFFER_SIZE 512
#define NUM_SYSEX_BUFFERS 128

#define WM_TRAYICON (WM_USER + 1)
#define IDM_QUIT 1


// Multimedia Class Scheduler Service Functions
typedef HANDLE (WINAPI *AvSetMmThreadCharacteristicsWFunc) (LPCWSTR TaskName, LPDWORD TaskIndex);
typedef BOOL (WINAPI *AvRevertMmThreadCharacteristicsFunc) (HANDLE AvrtHandle);

typedef HRESULT (WINAPI *DirectSoundCreateFunc)(LPGUID lpGuid, LPDIRECTSOUND* ppDS, LPUNKNOWN pUnkOuter);


static HMIDIIN hMidiIn;
static HANDLE hThread;
static HWAVEOUT hWaveOut;
static unsigned int midi_sysex_index;
static volatile int midi_closing, midi_event_written, quit_program;
static CRITICAL_SECTION midi_sysex_critsec;
static uint8_t midi_sysex_buffer[NUM_SYSEX_BUFFERS * SYSEX_BUFFER_SIZE];
static MIDIHDR midi_sysex_header[NUM_SYSEX_BUFFERS];

static HMODULE hAvrt;
static AvSetMmThreadCharacteristicsWFunc dyn_AvSetMmThreadCharacteristicsW;
static AvRevertMmThreadCharacteristicsFunc dyn_AvRevertMmThreadCharacteristics;

static D77_SETINGS d77_settings;
static int run_in_tray;
static const _TCHAR *data_filepath = _T("dswebWDM.dat");
#ifdef INDIRECT_64BIT
static const _TCHAR *lib_filepath = _T("d77_lib.dll");
#endif
static const _TCHAR *midi_port_name = NULL;

static int datafile_len;
static uint8_t *datafile_ptr;

static unsigned int frequency, num_channels, bytes_per_call, samples_per_call, num_subbuffers, subbuf_counter;
static volatile unsigned int freebuf_index;

static WAVEHDR wave_header[64];
#if defined(INDIRECT_64BIT) || defined(PTROFS_64BIT)
static uint8_t *midi_buffer;
static uint32_t *event_buffer;
#else
static uint8_t midi_buffer[65536];
static uint32_t event_buffer[32768 + 16384];
#endif

static volatile int event_read_index;
static volatile int event_write_index;

static int output_type;

static HMODULE hDSound;
static DirectSoundCreateFunc dyn_DirectSoundCreate;
static LPDIRECTSOUND pDirectSound;
static LPDIRECTSOUNDBUFFER pDirectSoundPrimary, pDirectSoundBuffer;

static IAudioClient *wasapi_client;
static IAudioRenderClient *wasapi_render;

static NOTIFYICONDATA notify_icon_data;
static HANDLE hWindowThread;

#define ICON_DWORD(a,b,c,d) ( ((DWORD)(a)) | (((DWORD)(b)) << 8) | (((DWORD)(c)) << 16) | (((DWORD)(d)) << 24) )
static const DWORD icon_pixel_data[2*32] =
{
    // AND mask
    ICON_DWORD(0x00,0x00,0x00,0x00), // 0
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00), // 8
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00), // 16
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00), // 24
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),

    // XOR mask
    ICON_DWORD(0xff,0xff,0xff,0xff), // 0
    ICON_DWORD(0xff,0xff,0xff,0xff),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x3f,0x0f,0xf3,0xfc),
    ICON_DWORD(0x3f,0x8f,0xf3,0xfc),
    ICON_DWORD(0x31,0xc0,0x30,0x0c),
    ICON_DWORD(0x30,0xc0,0x70,0x1c),
    ICON_DWORD(0x30,0xc0,0xe0,0x38), // 8
    ICON_DWORD(0x30,0xc1,0xc0,0x70),
    ICON_DWORD(0x30,0xc3,0x80,0xe0),
    ICON_DWORD(0x31,0xc7,0x01,0xc0),
    ICON_DWORD(0x3f,0x8e,0x03,0x80),
    ICON_DWORD(0x3f,0x0c,0x03,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0xff,0xff,0xff,0xff), // 16
    ICON_DWORD(0xff,0xff,0xff,0xff),
    ICON_DWORD(0xc0,0x1c,0xc0,0x73),
    ICON_DWORD(0xc0,0x0c,0xc0,0x33),
    ICON_DWORD(0xcc,0xcc,0xff,0x33),
    ICON_DWORD(0xcc,0xcc,0xff,0x33),
    ICON_DWORD(0xcc,0xcc,0xcf,0x33),
    ICON_DWORD(0xcc,0xcc,0xcf,0x33),
    ICON_DWORD(0xcc,0xcc,0xcf,0x33), // 24
    ICON_DWORD(0xcc,0xcc,0xcf,0x33),
    ICON_DWORD(0xcc,0xcc,0xc0,0x33),
    ICON_DWORD(0xcc,0xcc,0xc0,0x73),
    ICON_DWORD(0xff,0xff,0xff,0xff),
    ICON_DWORD(0xff,0xff,0xff,0xff),
    ICON_DWORD(0x00,0x00,0x00,0x00),
    ICON_DWORD(0x00,0x00,0x00,0x00),
};


static INLINE unsigned int next_counter_value(unsigned int counter)
{
    counter++;
    if (counter >= num_subbuffers) counter = 0;
    return counter;
}

static void write_short_event(uint32_t event)
{
    int read_index, write_index;
    unsigned int free_space;

    // read global volatile variables to local variables
    read_index = event_read_index;
    write_index = event_write_index;

    if (write_index >= read_index)
    {
        free_space = 32767 - (write_index - read_index);
    }
    else
    {
        free_space = (read_index - write_index) - 1;
    }

    if (free_space == 0)
    {
        _ftprintf(stderr, _T("Event buffer overflow\n"));
        return;
    }

    // write event to event buffer
    event_buffer[write_index] = event;
    write_index = (write_index + 1) & 0x7fff;

    // update global volatile variable
    event_write_index = write_index;

    midi_event_written = 1;
}

static void write_long_event(const uint8_t *event, unsigned int length)
{
    int read_index, write_index;
    unsigned int free_space, len2;

    // read global volatile variables to local variables
    read_index = event_read_index;
    write_index = event_write_index;

    if (write_index >= read_index)
    {
        free_space = 32767 - (write_index - read_index);
    }
    else
    {
        free_space = (read_index - write_index) - 1;
    }

    len2 = 1 + ((length + 3) >> 2);

    if ((len2 > free_space) || (length >= 65536))
    {
        _ftprintf(stderr, _T("Event buffer overflow\n"));
        return;
    }

    // write event to event buffer
    event_buffer[write_index] = 0xff000000 | length;
    write_index = (write_index + 1) & 0x7fff;

    if ((write_index >= read_index) && ((int)length > (32768 - write_index) << 2))
    {
        // WebSynth D-77 doesn't support sysex fragments
        // instead of splitting the sysex into two parts, continue writing the second part into extra provided area

        memcpy(&(event_buffer[write_index]), event, length);
        write_index = 0;
    }
    else
    {
        memcpy(&(event_buffer[write_index]), event, length);
        write_index = (write_index + ((length + 3) >> 2)) & 0x7fff;
    }

    // update global volatile variable
    event_write_index = write_index;

    midi_event_written = 1;
}

static void process_event(const uint8_t *data, uint32_t length)
{
    switch (data[0] >> 4)
    {
        case 0x09:
            write_short_event(data[0] | (data[1] << 8) | (data[2] << 16));

#ifdef PRINT_EVENTS
            _tprintf(_T("Note ON, channel:%d note:%d velocity:%d\n"), data[0] & 0x0f, data[1], data[2]);
#endif

            break;

        case 0x08:
            write_short_event(data[0] | (data[1] << 8) | (data[2] << 16));

#ifdef PRINT_EVENTS
            _tprintf(_T("Note OFF, channel:%d note:%d velocity:%d\n"), data[0] & 0x0f, data[1], data[2]);
#endif

            break;

        case 0x0a:
            // Not used by WebSynth D-77
#if 0
            write_short_event(data[0] | (data[1] << 8) | (data[2] << 16));
#endif

#ifdef PRINT_EVENTS
            _tprintf(_T("Keypress, channel:%d note:%d velocity:%d\n"), data[0] & 0x0f, data[1], data[2]);
#endif

            break;

        case 0x0b:
            write_short_event(data[0] | (data[1] << 8) | (data[2] << 16));

#ifdef PRINT_EVENTS
            _tprintf(_T("Controller, channel:%d param:%d value:%d\n"), data[0] & 0x0f, data[1], data[2]);
#endif

            break;

        case 0x0c:
            write_short_event(data[0] | (data[1] << 8));

#ifdef PRINT_EVENTS
            _tprintf(_T("Program change, channel:%d value:%d\n"), data[0] & 0x0f, data[1]);
#endif

            break;

        case 0x0d:
            write_short_event(data[0] | (data[1] << 8));

#ifdef PRINT_EVENTS
            _tprintf(_T("Channel pressure, channel:%d value:%d\n"), data[0] & 0x0f, data[1]);
#endif

            break;

        case 0x0e:
            write_short_event(data[0] | (data[1] << 8) | (data[2] << 16));

#ifdef PRINT_EVENTS
            _tprintf(_T("Pitch bend, channel:%d value:%d\n"), data[0] & 0x0f, (data[1] | (data[2] << 7)) - 0x2000);
#endif

            break;

        case 0x0f:
            switch (data[0] & 0x0f)
            {
                case 0x00:
                case 0x07:
                    // WebSynth D-77 doesn't support sysex fragments
                    write_long_event(data, length);

#ifdef PRINT_EVENTS
                    _tprintf(_T("SysEx (fragment) of size %d\n"), length);
#endif

                    break;

                case 0x01:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0] | (data[1] << 8));
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("MTC Quarter Frame, value:%d\n"), data[1]);
#endif

                    break;

                case 0x02:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0] | (data[1] << 8) | (data[2] << 16));
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Song Position, value:%d\n"), (data[1] | (data[2] << 7)) - 0x2000);
#endif

                    break;

                case 0x03:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0] | (data[1] << 8));
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Song Select, value:%d\n"), data[1]);
#endif

                    break;

                case 0x06:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Tune Request\n"));
#endif

                    break;

                case 0x08:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Clock\n"));
#endif

                    break;

                case 0x09:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Tick\n"));
#endif

                    break;

                case 0x0a:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Start\n"));
#endif

                    break;

                case 0x0b:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Continue\n"));
#endif

                    break;

                case 0x0c:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Stop\n"));
#endif

                    break;

                case 0x0e:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Active Sense\n"));
#endif

                    break;

                case 0x0f:
                    // Not used by WebSynth D-77
#if 0
                    write_short_event(data[0]);
#endif

#ifdef PRINT_EVENTS
                    _tprintf(_T("Reset\n"));
#endif

                    break;

                default:
                    break;
        }

        default:
            if (length > 0)
            {
                write_long_event(data, length);

#ifdef PRINT_EVENTS
                _tprintf(_T("SysEx (fragment) of size %d\n"), length);
#endif
            }

            break;
    }
}

static void CALLBACK midi_in_callback(HMIDIIN hMidiIn, UINT wMsg, SIZE_T dwInstance, SIZE_T dwParam1, SIZE_T dwParam2)
{
    MIDIHDR *header;
    uint8_t data[4];

    switch (wMsg)
    {
        case MIM_OPEN:
            _tprintf(_T("Device opened\n"));
            break;

        case MIM_CLOSE:
            _tprintf(_T("Device closed\n"));
            break;

        case MIM_DATA:
        case MIM_MOREDATA:
            data[0] = (uint8_t)dwParam1;
            data[1] = (uint8_t)(dwParam1 >> 8);
            data[2] = (uint8_t)(dwParam1 >> 16);
            process_event(data, 0);
            break;

        case MIM_LONGDATA:
        case MIM_LONGERROR:
            header = (MIDIHDR *)dwParam1;
            if (header->dwBytesRecorded > 0)
            {
                process_event((uint8_t *)header->lpData, header->dwBytesRecorded);
            }

            EnterCriticalSection(&midi_sysex_critsec);
            header->dwUser = 1;
            LeaveCriticalSection(&midi_sysex_critsec);

            break;

        case MIM_ERROR:
            break;

        default:
            break;
    }
}

static void CALLBACK wave_out_callback(HWAVEOUT hWaveOut, UINT uMsg, SIZE_T dwInstance, SIZE_T dwParam1, SIZE_T dwParam2)
{
    if (uMsg == WOM_DONE)
    {
        freebuf_index = next_counter_value(freebuf_index);
    }
}

static DWORD WINAPI midi_sysex_thread(LPVOID lpParameter)
{
    HANDLE hAvrtHandle;
    DWORD dwTaskIndex;

    hAvrtHandle = NULL;
    dwTaskIndex = 0;
    if (hAvrt != NULL)
    {
        hAvrtHandle = dyn_AvSetMmThreadCharacteristicsW(L"Pro Audio", &dwTaskIndex);
    }
    if (hAvrtHandle == NULL)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    }

    while (!midi_closing)
    {
        EnterCriticalSection(&midi_sysex_critsec);
        while ((midi_sysex_header[midi_sysex_index].dwFlags & MHDR_DONE) && (midi_sysex_header[midi_sysex_index].dwUser))
        {
            if (MMSYSERR_NOERROR != midiInUnprepareHeader(hMidiIn, &(midi_sysex_header[midi_sysex_index]), sizeof(MIDIHDR)))
            {
                break;
            }

            midi_sysex_header[midi_sysex_index].dwBytesRecorded = 0;
            midi_sysex_header[midi_sysex_index].dwOffset = 0;
            midi_sysex_header[midi_sysex_index].dwFlags = 0;
            midi_sysex_header[midi_sysex_index].dwUser = 0;

            if (MMSYSERR_NOERROR != midiInPrepareHeader(hMidiIn, &(midi_sysex_header[midi_sysex_index]), sizeof(MIDIHDR)))
            {
                midi_sysex_header[midi_sysex_index].dwFlags |= MHDR_DONE;
                midi_sysex_header[midi_sysex_index].dwUser = 1;
                break;
            }

            if (MMSYSERR_NOERROR != midiInAddBuffer(hMidiIn, &(midi_sysex_header[midi_sysex_index]), sizeof(MIDIHDR)))
            {
                midi_sysex_header[midi_sysex_index].dwFlags |= MHDR_DONE;
                midi_sysex_header[midi_sysex_index].dwUser = 1;
                break;
            }

            midi_sysex_index++;
            if (midi_sysex_index >= NUM_SYSEX_BUFFERS) midi_sysex_index = 0;
        }
        LeaveCriticalSection(&midi_sysex_critsec);

        Sleep(10);
    }

    if (hAvrtHandle != NULL)
    {
        dyn_AvRevertMmThreadCharacteristics(hAvrtHandle);
    }

    return 0;
}

static void list_ports(void)
{
    UINT num_devices, devid;
    MIDIINCAPS midicaps;

    num_devices = midiInGetNumDevs();
    if (num_devices == 0)
    {
        _tprintf(_T("No MIDI input ports found\n"));
    }
    else
    {
        _tprintf(_T("MIDI input ports:\n"));

        for (devid = 0; devid < num_devices; devid++)
        {
            if (MMSYSERR_NOERROR != midiInGetDevCaps(devid, &midicaps, sizeof(midicaps))) continue;

            _tprintf(_T("%u: %s\n"), devid, midicaps.szPname);
        }
    }

    exit(1);
}

static void usage(const _TCHAR *progname)
{
    static const _TCHAR basename[] = _T("d77_winmidi");

    if (progname == NULL)
    {
        progname = basename;
    }
    else
    {
        const _TCHAR *slash;

        slash = _tcsrchr(progname, _T('/'));
        if (slash != NULL)
        {
            progname = slash + 1;
        }
    }

    _tprintf(
        _T("%s - WebSynth D-77\n")
        _T("Usage: %s [OPTIONS]...\n")
        _T("  -i NAME  MIDI input port (name or number)\n")
        _T("  -o NUM   Output type (0=autodetect [default], 1=WaveOut, 2=DirectSound, 3=WASAPI)\n")
        _T("  -w PATH  Datafile path (path to dsweb*.dat)\n")
#ifdef INDIRECT_64BIT
        _T("  -b PATH  Library path (path to d77_lib.so)\n")
#endif
        _T("  -f NUM   Frequency (22050/44100 Hz [default=44100])\n")
        _T("  -p NUM   Polyphony (8-256 [default=256])\n")
        _T("  -m NUM   Master volume (0-200 [default=100])\n")
        _T("  -r NUM   Reverb effect (0=off, 1=on [default])\n")
        _T("  -c NUM   Chorus effect (0=off, 1=on [default])\n")
        _T("  -l NUM   Cpu load (20-85 [default=60])\n")
        _T("  -d       Run in system tray\n")
        _T("  -s       List MIDI input ports\n")
        _T("  -h       Help\n")
        _T("Advanced parameters:\n")
        _T("  -aRevAdj NUM     (0-200 [default=95])\n")
        _T("  -aChoAdj NUM     (0-200 [default=70])\n")
        _T("  -aOutLev NUM     (0-200 [default=110])\n")
        _T("  -aRevFb NUM      (0-200 [default=95])\n")
        _T("  -aRevDrm NUM     (0-200 [default=80])\n")
        _T("  -aResoUpAdj NUM  (0-100 [default=40])\n"),
        basename,
        progname
    );
    exit(1);
}

NOINLINE static void read_arguments(int argc, _TCHAR *argv[]);
static void read_arguments(int argc, _TCHAR *argv[])
{
    int i, j;

    // default settings from .ini file
    d77_settings.dwSamplingFreq = 44100;
    d77_settings.dwPolyphony = 256;
    d77_settings.dwCpuLoadL = 60;
    d77_settings.dwCpuLoadH = 90;
    d77_settings.dwRevSw = 1;
    d77_settings.dwChoSw = 1;
    d77_settings.dwMVol = 100;
    d77_settings.dwRevAdj = 95;
    d77_settings.dwChoAdj = 70;
    d77_settings.dwOutLev = 110;
    d77_settings.dwRevFb = 95;
    d77_settings.dwRevDrm = 80;
    d77_settings.dwResoUpAdj = 40;
    d77_settings.dwCacheSize = 3;
    d77_settings.dwTimeReso = 80;

    run_in_tray = 0;
    output_type = -1;

    for (i = 1; i < argc; i++)
    {
        if (argv[i][0] == _T('-') && argv[i][1] != 0 && argv[i][2] == 0)
        {
            switch (argv[i][1])
            {
                case _T('i'): // midi port name
                    if ((i + 1) < argc)
                    {
                        i++;
                        midi_port_name = argv[i];
                    }
                    break;
                case _T('o'): // output type
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j >= 0 && j <= 3)
                        {
                            output_type = j - 1;
                        }
                    }
                    break;
                case _T('w'): // data file
                    if ((i + 1) < argc)
                    {
                        i++;
                        data_filepath = argv[i];
                    }
                    break;
#ifdef INDIRECT_64BIT
                case _T('b'): // library
                    if ((i + 1) < argc)
                    {
                        i++;
                        lib_filepath = argv[i];
                    }
                    break;
#endif
                case _T('f'): // frequency
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j == 22050 || j == 44100)
                        {
                            d77_settings.dwSamplingFreq = j;
                        }
                    }
                    break;
                case _T('p'): // polyphony
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j >= 8 && j <= 256)
                        {
                            d77_settings.dwPolyphony = j;
                        }
                    }
                    break;
                case _T('m'): // master volume
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j >= 0 && j <= 200)
                        {
                            d77_settings.dwMVol = j;
                        }
                    }
                    break;
                case _T('r'): // reverb effect
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j >= 0 && j <= 1)
                        {
                            d77_settings.dwRevSw = j;
                        }
                    }
                    break;
                case _T('c'): // chorus effect
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j >= 0 && j <= 1)
                        {
                            d77_settings.dwChoSw = j;
                        }
                    }
                    break;
                case _T('l'): // cpu load
                    if ((i + 1) < argc)
                    {
                        i++;
                        j = _ttoi(argv[i]);
                        if (j >= 20 && j <= 85)
                        {
                            d77_settings.dwCpuLoadL = j;
                        }
                    }
                    break;
                case _T('d'): // run in system tray
                    run_in_tray = 1;
                    break;
                case _T('s'): // list midi ports
                    list_ports();
                case _T('h'): // help
                    usage(argv[0]);
                default:
                    break;
            }
        }
        else if (argv[i][0] == _T('-') && argv[i][1] == _T('a'))
        {
            if (0 == _tcscmp(argv[i] + 2, _T("RevAdj")))
            {
                if ((i + 1) < argc)
                {
                    i++;
                    j = _ttoi(argv[i]);
                    if (j >= 0 && j <= 200)
                    {
                        d77_settings.dwRevAdj = j;
                    }
                }
            }
            else if (0 == _tcscmp(argv[i] + 2, _T("ChoAdj")))
            {
                if ((i + 1) < argc)
                {
                    i++;
                    j = _ttoi(argv[i]);
                    if (j >= 0 && j <= 200)
                    {
                        d77_settings.dwChoAdj = j;
                    }
                }
            }
            else if (0 == _tcscmp(argv[i] + 2, _T("OutLev")))
            {
                if ((i + 1) < argc)
                {
                    i++;
                    j = _ttoi(argv[i]);
                    if (j >= 0 && j <= 200)
                    {
                        d77_settings.dwOutLev = j;
                    }
                }
            }
            else if (0 == _tcscmp(argv[i] + 2, _T("RevFb")))
            {
                if ((i + 1) < argc)
                {
                    i++;
                    j = _ttoi(argv[i]);
                    if (j >= 0 && j <= 200)
                    {
                        d77_settings.dwRevFb = j;
                    }
                }
            }
            else if (0 == _tcscmp(argv[i] + 2, _T("RevDrm")))
            {
                if ((i + 1) < argc)
                {
                    i++;
                    j = _ttoi(argv[i]);
                    if (j >= 0 && j <= 200)
                    {
                        d77_settings.dwRevDrm = j;
                    }
                }
            }
            else if (0 == _tcscmp(argv[i] + 2, _T("ResoUpAdj")))
            {
                if ((i + 1) < argc)
                {
                    i++;
                    j = _ttoi(argv[i]);
                    if (j >= 0 && j <= 100)
                    {
                        d77_settings.dwResoUpAdj = j;
                    }
                }
            }
        }
        else if (_tcscmp(argv[i], _T("--help")) == 0)
        {
            usage(argv[0]);
        }
    }

    if (midi_port_name == NULL)
    {
        _tprintf(_T("MIDI input port not specified\n\n"));
        list_ports();
    }
}


static void load_windows_dlls(void)
{
    hAvrt = LoadLibraryEx(_T("avrt.dll"), NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (hAvrt != NULL)
    {
        dyn_AvSetMmThreadCharacteristicsW = (AvSetMmThreadCharacteristicsWFunc)GetProcAddress(hAvrt, "AvSetMmThreadCharacteristicsW");
        dyn_AvRevertMmThreadCharacteristics = (AvRevertMmThreadCharacteristicsFunc)GetProcAddress(hAvrt, "AvRevertMmThreadCharacteristics");
        if ((dyn_AvSetMmThreadCharacteristicsW == NULL) || (dyn_AvRevertMmThreadCharacteristics == NULL))
        {
            FreeLibrary(hAvrt);
            hAvrt = NULL;
        }
    }
}

static int load_data_file(void)
{
    HANDLE hFile;
    DWORD dwLow, dwHigh, dwRead;

    hFile = CreateFile(data_filepath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return -1;

    dwLow = GetFileSize(hFile, &dwHigh);
    if (dwLow == INVALID_FILE_SIZE)
    {
        if (GetLastError() != NO_ERROR)
        {
            CloseHandle(hFile);
            return -2;
        }
    }

    if (dwHigh != 0)
    {
        CloseHandle(hFile);
        return -3;
    }

#if defined(INDIRECT_64BIT) || defined(PTROFS_64BIT)
    datafile_ptr = (uint8_t *)D77_AllocateMemory(dwLow);
#else
    datafile_ptr = (uint8_t *)HeapAlloc(GetProcessHeap(), 0, dwLow);
#endif
    if (datafile_ptr == NULL)
    {
        CloseHandle(hFile);
        return -4;
    }

    datafile_len = dwHigh = dwLow;

    while (dwHigh)
    {
        if (!ReadFile(hFile, datafile_ptr + dwLow - dwHigh, dwHigh, &dwRead, NULL)) break;

        dwHigh -= dwRead;
    }

    CloseHandle(hFile);

    if (dwHigh)
    {
#if defined(INDIRECT_64BIT) || defined(PTROFS_64BIT)
        D77_FreeMemory(datafile_ptr, datafile_len);
#else
        HeapFree(GetProcessHeap(), 0, datafile_ptr);
#endif
        return -5;
    }

    return 0;
}


static void stop_synth(void)
{
#if defined(INDIRECT_64BIT) || defined(PTROFS_64BIT)
    D77_FreeMemory(midi_buffer, 65536 + (32768 + 16384) * sizeof(uint32_t));
    D77_FreeMemory(datafile_ptr, datafile_len);
#ifdef INDIRECT_64BIT
    D77_FreeLibrary();
#endif
#else
    HeapFree(GetProcessHeap(), 0, datafile_ptr);
#endif
}

NOINLINE static int start_synth(void);
static int start_synth(void)
{
    D77_PARAMETERS *d77_parameters;

#ifdef INDIRECT_64BIT
    if (!D77_LoadLibrary((const char *)lib_filepath))
    {
        _ftprintf(stderr, _T("Error loading library: %s\n"), lib_filepath);
        return -1;
    }
#endif

#ifdef PTROFS_64BIT
    if (!D77_InitializePointerOffset())
    {
        _ftprintf(stderr, _T("Error initializing pointer offset\n"));
        return -1;
    }
#endif

    load_windows_dlls();

    if (load_data_file() < 0)
    {
        _ftprintf(stderr, _T("Error opening DATA file: %s\n"), data_filepath);
        return -2;
    }

#if defined(INDIRECT_64BIT) || defined(PTROFS_64BIT)
    midi_buffer = (uint8_t *)D77_AllocateMemory(65536 + (32768 + 16384) * sizeof(uint32_t));
    if (midi_buffer == NULL)
    {
        stop_synth();
        _ftprintf(stderr, _T("Error allocating memory buffers\n"));
        return -3;
    }
    event_buffer = (uint32_t *)(midi_buffer + 65536);
#endif

    // initialize D77
#if defined(INDIRECT_64BIT) || defined(PTROFS_64BIT)
    memcpy(event_buffer, &d77_settings, sizeof(D77_SETINGS));
    D77_ValidateSettings((D77_SETINGS *)event_buffer);
    memcpy(&d77_settings, event_buffer, sizeof(D77_SETINGS));
#else
    D77_ValidateSettings(&d77_settings);
#endif

    if (!D77_InitializeDataFile(datafile_ptr, datafile_len - 4))
    {
        stop_synth();
        _ftprintf(stderr, _T("Error initializing DATA file\n"));
        return -4;
    }

    if (!D77_InitializeSynth(d77_settings.dwSamplingFreq, d77_settings.dwPolyphony, d77_settings.dwTimeReso))
    {
        stop_synth();
        _ftprintf(stderr, _T("Error initializing synth\n"));
        return -5;
    }

    D77_InitializeUnknown(0);
    D77_InitializeEffect(D77_EFFECT_Reverb, d77_settings.dwRevSw ? 1 : 0);
    D77_InitializeEffect(D77_EFFECT_Chorus, d77_settings.dwChoSw ? 1 : 0);
    D77_InitializeCpuLoad(d77_settings.dwCpuLoadL, d77_settings.dwCpuLoadH);

    d77_parameters = (D77_PARAMETERS *)event_buffer;
    d77_parameters->wChoAdj = d77_settings.dwChoAdj;
    d77_parameters->wRevAdj = d77_settings.dwRevAdj;
    d77_parameters->wRevDrm = d77_settings.dwRevDrm;
    d77_parameters->wRevFb = d77_settings.dwRevFb;
    d77_parameters->wOutLev = d77_settings.dwOutLev;
    d77_parameters->wResoUpAdj = d77_settings.dwResoUpAdj;

    D77_InitializeParameters(d77_parameters);

    D77_InitializeMasterVolume(d77_settings.dwMVol);


    // prepare output buffer
    num_channels = 2;
    frequency = d77_settings.dwSamplingFreq;
    samples_per_call = D77_GetRenderedSamplesPerCall();
    bytes_per_call = samples_per_call * num_channels * sizeof(int16_t);

    num_subbuffers = (unsigned int)((4096 * (int64_t)frequency) / (11025 * (int64_t)samples_per_call));
    if (num_subbuffers > 65536 / bytes_per_call)
    {
        num_subbuffers = 65536 / bytes_per_call;
    }
    if (num_subbuffers > 64)
    {
        num_subbuffers = 64;
    }
    else if (num_subbuffers < 4)
    {
        stop_synth();
        _ftprintf(stderr, _T("Unsupported playback parameters: %i, %i, %i\n"), num_channels, frequency, samples_per_call);
        return -3;
    }


    // prepare variables
    event_read_index = 0;
    event_write_index = 0;
    subbuf_counter = 0;
    memset(midi_buffer, 0, 65536);


    return 0;
}

static void close_midi_port(void)
{
    int index;

    midi_closing = 1;
    WaitForSingleObject(hThread, INFINITE);
    CloseHandle(hThread);

    midiInStop(hMidiIn);
    midiInReset(hMidiIn);
    for (index = 0; index < NUM_SYSEX_BUFFERS; index++)
    {
        midiInUnprepareHeader(hMidiIn, &(midi_sysex_header[index]), sizeof(MIDIHDR));
    }
    midiInClose(hMidiIn);

    DeleteCriticalSection(&midi_sysex_critsec);
}

NOINLINE static int open_midi_port(void);
static int open_midi_port(void)
{
    UINT num_devices, devid;
    MIDIINCAPS midicaps;
    long device_num;
    int index;
    TCHAR *endptr;
    MMRESULT result;
    TCHAR text[256];
    DWORD threadId;

    num_devices = midiInGetNumDevs();

    errno = 0;
    device_num = _tcstol(midi_port_name, &endptr, 10);
    if ((errno == 0) && (*endptr == 0) && (device_num >= 0) && ((unsigned long)device_num < num_devices))
    {
        devid = (UINT)device_num;
        if (MMSYSERR_NOERROR == midiInGetDevCaps(devid, &midicaps, sizeof(midicaps)))
        {
            _tprintf(_T("MIDI input port: %s\n"), midicaps.szPname);
        }
    }
    else
    {
        for (devid = 0; devid < num_devices; devid++)
        {
            if (MMSYSERR_NOERROR != midiInGetDevCaps(devid, &midicaps, sizeof(midicaps))) continue;

            if (_tcscmp(midicaps.szPname, midi_port_name) == 0)
            {
                _tprintf(_T("MIDI input port: %s\n"), midicaps.szPname);
                break;
            }
        }

        if (devid >= num_devices)
        {
            _ftprintf(stderr, _T("MIDI input port not found\n"));
            return -1;
        }
    }


    hMidiIn = NULL;
    result = midiInOpen(&hMidiIn, devid, (SIZE_T)midi_in_callback, 0, CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR)
    {
        midiInGetErrorText(result, text, 256);
        _ftprintf(stderr, _T("Error opening MIDI input port: %i\n%s\n"), result, text);
        return -2;
    }

    // prepare buffers for sysex messages
    memset(midi_sysex_header, 0, NUM_SYSEX_BUFFERS * sizeof(MIDIHDR));
    for (index = 0; index < NUM_SYSEX_BUFFERS; index++)
    {
        midi_sysex_header[index].lpData = (LPSTR)(midi_sysex_buffer + index * SYSEX_BUFFER_SIZE);
        midi_sysex_header[index].dwBufferLength = SYSEX_BUFFER_SIZE;

        result = midiInPrepareHeader(hMidiIn, &(midi_sysex_header[index]), sizeof(MIDIHDR));
        if (result != MMSYSERR_NOERROR)
        {
            midiInGetErrorText(result, text, 256);
            _ftprintf(stderr, _T("Error preparing midi header: %i\n%s\n"), result, text);
            midiInReset(hMidiIn);
            for (index--; index >= 0; index--)
            {
                midiInUnprepareHeader(hMidiIn, &(midi_sysex_header[index]), sizeof(MIDIHDR));
            }
            midiInClose(hMidiIn);
            return -3;
        }

        result = midiInAddBuffer(hMidiIn, &(midi_sysex_header[index]), sizeof(MIDIHDR));
        if (result != MMSYSERR_NOERROR)
        {
            midiInGetErrorText(result, text, 256);
            _ftprintf(stderr, _T("Error adding midi header: %i\n%s\n"), result, text);
            midiInReset(hMidiIn);
            for (; index >= 0; index--)
            {
                midiInUnprepareHeader(hMidiIn, &(midi_sysex_header[index]), sizeof(MIDIHDR));
            }
            midiInClose(hMidiIn);
            return -4;
        }
    }

    InitializeCriticalSection(&midi_sysex_critsec);

    midi_sysex_index = 0;
    midi_closing = 0;
    midi_event_written = 0;
    quit_program = 0;

    hThread = CreateThread(NULL, 65536, &midi_sysex_thread, NULL, 0, &threadId);
    if (hThread == NULL)
    {
        _ftprintf(stderr, _T("Error creating thread: %i\n"), (int)GetLastError());
        midiInReset(hMidiIn);
        for (index = 0; index < NUM_SYSEX_BUFFERS; index++)
        {
            midiInUnprepareHeader(hMidiIn, &(midi_sysex_header[index]), sizeof(MIDIHDR));
        }
        midiInClose(hMidiIn);
        DeleteCriticalSection(&midi_sysex_critsec);
        return -5;
    }

    result = midiInStart(hMidiIn);
    if (result != MMSYSERR_NOERROR)
    {
        midiInGetErrorText(result, text, 256);
        _ftprintf(stderr, _T("Error starting MIDI input port: %i\n%s\n"), result, text);
        close_midi_port();
        return -6;
    }

    return 0;
}


static int open_pcm_output_wasapi(WAVEFORMATEX *wfx)
{
    int retval;
    HRESULT hr;
    IMMDeviceEnumerator *enumerator;
    IMMDevice *device;

    hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr))
    {
        if (output_type >= 0)
        {
            _ftprintf(stderr, _T("Error initializing COM library: %li\n"), hr);
        }
        return -1;
    }

    hr = CoCreateInstance(REF(CLSID_MMDeviceEnumerator), NULL, CLSCTX_ALL, REF(IID_IMMDeviceEnumerator), (void **)&enumerator);
    if (FAILED(hr))
    {
        if (output_type >= 0)
        {
            _ftprintf(stderr, _T("Error creating WASAPI object: %li\n"), hr);
        }
        retval = -2;
        goto error1;
    }

    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eRender, eMultimedia, &device);
    IMMDeviceEnumerator_Release(enumerator);
    if (FAILED(hr))
    {
        _ftprintf(stderr, _T("Error getting default audio point: %li\n"), hr);
        retval = -3;
        goto error1;
    }

    hr = IMMDevice_Activate(device, REF(IID_IAudioClient), CLSCTX_ALL, NULL, (void **)&wasapi_client);
    IMMDevice_Release(device);
    if (FAILED(hr))
    {
        _ftprintf(stderr, _T("Error activating audio device: %li\n"), hr);
        retval = -4;
        goto error1;
    }

    hr = IAudioClient_Initialize(
        wasapi_client,
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
        (((num_subbuffers * samples_per_call) * (uint64_t)10000000u) + (wfx->nSamplesPerSec - 1)) / wfx->nSamplesPerSec,
        0,
        wfx,
        NULL
    );
    if (FAILED(hr))
    {
        _ftprintf(stderr, _T("Error initializing audio client: %li\n"), hr);
        retval = -5;
        goto error2;
    }

    hr = IAudioClient_GetService(wasapi_client, REF(IID_IAudioRenderClient), (void **)&wasapi_render);
    if (FAILED(hr))
    {
        _ftprintf(stderr, _T("Error getting audio render client: %li\n"), hr);
        retval = -6;
        goto error2;
    }

    return 0;

error2:
    IAudioClient_Release(wasapi_client);
error1:
    CoUninitialize();
    return retval;
}

static int open_pcm_output_dsound(WAVEFORMATEX *wfx)
{
    int retval;
    HRESULT result;
    DSBUFFERDESC desc;

    hDSound = LoadLibraryEx(_T("dsound.dll"), NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (hDSound == NULL)
    {
        if (output_type >= 0)
        {
            _ftprintf(stderr, _T("Error loading DirectSound library\n"));
        }
        return -1;
    }

    dyn_DirectSoundCreate = (DirectSoundCreateFunc)GetProcAddress(hDSound, "DirectSoundCreate");
    if (dyn_DirectSoundCreate == NULL)
    {
        if (output_type >= 0)
        {
            _ftprintf(stderr, _T("Error loading DirectSound library\n"));
        }
        retval = -2;
        goto error1;
    }

    result = dyn_DirectSoundCreate(NULL, &pDirectSound, NULL);
    if (result != DS_OK)
    {
        _ftprintf(stderr, _T("Error creating DirectSound object: %li\n"), result);
        retval = -3;
        goto error1;
    }

    result = IDirectSound_SetCooperativeLevel(pDirectSound, GetDesktopWindow(), DSSCL_PRIORITY);
    if (result != DS_OK)
    {
        _ftprintf(stderr, _T("Error setting DirectSound cooperative level: %li\n"), result);
        retval = -4;
        goto error2;
    }

    memset(&desc, 0, sizeof(desc));
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DSBCAPS_PRIMARYBUFFER;
    result = IDirectSound_CreateSoundBuffer(pDirectSound, &desc, &pDirectSoundPrimary, NULL);
    if (result != DS_OK)
    {
        _ftprintf(stderr, _T("Error creating DirectSound primary buffer: %li\n"), result);
        retval = -5;
        goto error2;
    }

    memset(&desc, 0, sizeof(desc));
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DSBCAPS_CTRLFREQUENCY | DSBCAPS_STICKYFOCUS | DSBCAPS_GLOBALFOCUS | DSBCAPS_GETCURRENTPOSITION2;
    desc.dwBufferBytes = num_subbuffers * bytes_per_call;
    desc.lpwfxFormat = wfx;
    result = IDirectSound_CreateSoundBuffer(pDirectSound, &desc, &pDirectSoundBuffer, NULL);
    if (result != DS_OK)
    {
        _ftprintf(stderr, _T("Error creating DirectSound buffer: %li\n"), result);
        retval = -6;
        goto error3;
    }

    result = IDirectSoundBuffer_SetFormat(pDirectSoundPrimary, wfx);
    if (result != DS_OK)
    {
        _ftprintf(stderr, _T("Error setting DirectSoundBuffer format: %li\n"), result);
        retval = -7;
        goto error4;
    }

    return 0;

error4:
    IDirectSoundBuffer_Release(pDirectSoundBuffer);
error3:
    IDirectSoundBuffer_Release(pDirectSoundPrimary);
error2:
    IDirectSound_Release(pDirectSound);
error1:
    FreeLibrary(hDSound);
    return retval;
}

NOINLINE static int open_pcm_output(void);
static int open_pcm_output(void)
{
    WAVEFORMATEX wfx;
    MMRESULT result;
    unsigned int index;
    TCHAR text[256];

    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = num_channels;
    wfx.nSamplesPerSec = frequency;
    wfx.nAvgBytesPerSec = 2 * num_channels * frequency;
    wfx.nBlockAlign = 2 * num_channels;
    wfx.wBitsPerSample = 16;
    wfx.cbSize = 0;

    if (output_type < 0 || output_type == 2)
    {
        if (!open_pcm_output_wasapi(&wfx))
        {
            _tprintf(_T("Output Type: %s\n"), _T("WASAPI"));
            output_type = 2;
            return 0;
        }
        else if (output_type >= 0) return -20;
    }

    if (output_type < 0 || output_type == 1)
    {
        if (!open_pcm_output_dsound(&wfx))
        {
            _tprintf(_T("Output Type: %s\n"), _T("DirectSound"));
            output_type = 1;
            return 0;
        }
        else if (output_type >= 0) return -10;
    }

    hWaveOut = NULL;
    result = waveOutOpen(&hWaveOut, WAVE_MAPPER, &wfx, (SIZE_T)&wave_out_callback, 0, CALLBACK_FUNCTION);
    if (result != MMSYSERR_NOERROR)
    {
        waveOutGetErrorText(result, text, 256);
        _ftprintf(stderr, _T("Error opening WAVE output: %i\n%s\n"), result, text);
        return -1;
    }

    memset(wave_header, 0, 64 * sizeof(WAVEHDR));
    for (index = 0; index < num_subbuffers; index++)
    {
        wave_header[index].lpData = (LPSTR)(&(midi_buffer[index * bytes_per_call]));
        wave_header[index].dwBufferLength = bytes_per_call;

        result = waveOutPrepareHeader(hWaveOut, &(wave_header[index]), sizeof(WAVEHDR));
        if (result != MMSYSERR_NOERROR)
        {
            waveOutGetErrorText(result, text, 256);
            _ftprintf(stderr, _T("Error preparing wave header: %i\n%s\n"), result, text);
            waveOutReset(hWaveOut);
            for (index--; index >= 0; index--)
            {
                waveOutUnprepareHeader(hWaveOut, &(wave_header[index]), sizeof(WAVEHDR));
            }
            waveOutClose(hWaveOut);
            return -2;
        }
    }

    _tprintf(_T("Output Type: %s\n"), _T("WaveOut"));
    output_type = 0;
    return 0;
}

static void close_pcm_output(void)
{
    unsigned int index;

    if (output_type == 2)
    {
        IAudioClient_Stop(wasapi_client);
        IAudioRenderClient_Release(wasapi_render);
        IAudioClient_Release(wasapi_client);
    }
    else if (output_type == 1)
    {
        IDirectSoundBuffer_Stop(pDirectSoundBuffer);
        IDirectSoundBuffer_Release(pDirectSoundBuffer);
        IDirectSoundBuffer_Release(pDirectSoundPrimary);
        IDirectSound_Release(pDirectSound);
        FreeLibrary(hDSound);
    }
    else
    {
        waveOutReset(hWaveOut);
        for (index = 0; index < num_subbuffers; index++)
        {
            waveOutUnprepareHeader(hWaveOut, &(wave_header[index]), sizeof(WAVEHDR));
        }
        waveOutClose(hWaveOut);
    }
}


static LRESULT CALLBACK window_procedure(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
{
    POINT pt;
    HMENU menu;

    switch (Msg)
    {
        case WM_TRAYICON:
            if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU)
            {
                menu = CreatePopupMenu();
                AppendMenu(menu, MF_STRING, IDM_QUIT, _T("Quit"));

                GetCursorPos(&pt);
                SetForegroundWindow(hWnd);
                TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hWnd, NULL);
                DestroyMenu(menu);
                PostMessage(hWnd, WM_NULL, 0, 0);
            }
            return 0;

        case WM_COMMAND:
            if (LOWORD(wParam) == IDM_QUIT && HIWORD(wParam) == 0)
            {
                DestroyWindow(hWnd);
            }
            return 0;

        case WM_DESTROY:
            Shell_NotifyIcon(NIM_DELETE, &notify_icon_data);
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProc(hWnd, Msg, wParam, lParam);
    }
}

static unsigned __stdcall window_thread(void *arglist)
{
    static const _TCHAR trayname[] = _T("WebSynth D-77");

    HINSTANCE hInst;
    WNDCLASS window_class;
    HBITMAP hBitmap;
    HICON hIcon;
    ICONINFO icon_info;
    HWND hWnd;
    MSG msg;

    hInst = GetModuleHandle(NULL);

    memset(&window_class, 0, sizeof(window_class));
    window_class.lpfnWndProc = &window_procedure;
    window_class.hInstance = hInst;
    window_class.lpszClassName = trayname;
    RegisterClass(&window_class);

    hBitmap = CreateBitmap(32, 2*32, 1, 1, icon_pixel_data);
    if (hBitmap != NULL)
    {
        icon_info.fIcon = TRUE;
        icon_info.hbmMask = hBitmap;
        icon_info.hbmColor = NULL;

        hIcon = CreateIconIndirect(&icon_info);

        DeleteObject(hBitmap);
    }
    else hIcon = NULL;

    hWnd = CreateWindowEx(0, window_class.lpszClassName, trayname, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hInst, NULL);

    memset(&notify_icon_data, 0, sizeof(notify_icon_data));
    notify_icon_data.cbSize = sizeof(notify_icon_data);
    notify_icon_data.hWnd = hWnd;
    notify_icon_data.uID = 1;
    notify_icon_data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    notify_icon_data.uCallbackMessage = WM_TRAYICON;
    notify_icon_data.hIcon = hIcon;

#if (defined(_MSC_VER) && __STDC_WANT_SECURE_LIB__) || (defined(__MINGW32__) && defined(_UCRT)) || (defined(__STDC_LIB_EXT1__) && __STDC_WANT_LIB_EXT1__)
    _tcscpy_s(notify_icon_data.szTip, sizeof(notify_icon_data.szTip) / sizeof(notify_icon_data.szTip[0]), trayname);
#else
    _tcscpy(notify_icon_data.szTip, trayname);
#endif

    Shell_NotifyIcon(NIM_ADD, &notify_icon_data);

    while (GetMessage(&msg, NULL, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    quit_program = 1;

    _endthreadex(0);
    return 0;
}

NOINLINE static void add_to_tray(void);
static void add_to_tray(void)
{
    unsigned threadId;

    FreeConsole();

    hWindowThread = (HANDLE)_beginthreadex(NULL, 0, &window_thread, NULL, 0, &threadId);
}

static int render_subbuffer(int num)
{
    int read_index, write_index, length;

    // read global volatile variables to local variables
    read_index = event_read_index;
    write_index = event_write_index;

    if (read_index != write_index)
    {
        do
        {
            if (event_buffer[read_index] & 0xff000000)
            {
                length = event_buffer[read_index] & 0x00ffffff;
                read_index = (read_index + 1) & 0x7fff;

                if ((read_index >= write_index) && (length > (32768 - read_index) << 2))
                {
                    // WebSynth D-77 doesn't support sysex fragments
                    // instead of splitting the sysex into two parts, the second part is written into extra provided area

                    D77_MidiMessageLong((uint8_t *)&(event_buffer[read_index]), length);
                    read_index = 0;
                }
                else
                {
                    D77_MidiMessageLong((uint8_t *)&(event_buffer[read_index]), length);
                    read_index = (read_index + ((length + 3) >> 2)) & 0x7fff;
                }
            }
            else
            {
                D77_MidiMessageShort(event_buffer[read_index]);
                read_index = (read_index + 1) & 0x7fff;
            }
        } while (read_index != write_index);

        // update global volatile variable
        event_read_index = read_index;
    }

    // render audio data
    if (!D77_RenderSamples((int16_t *) &(midi_buffer[num * bytes_per_call])))
    {
        return -1;
    }

    return 0;
}

NOINLINE static void main_loop(void);
static void main_loop(void)
{
    unsigned int index, is_paused, has_console;
    DWORD last_written_time, current_time, status, play_cursor, write_cursor, write_position, bytes_available, audio_bytes1, audio_bytes2;
    UINT32 buffer_padding;
    LPVOID audio_ptr1, audio_ptr2;
    HRESULT result;
    HANDLE hAvrtHandle, hInput;
    DWORD dwTaskIndex, mode;

    hAvrtHandle = NULL;
    dwTaskIndex = 0;
    if (hAvrt != NULL)
    {
        hAvrtHandle = dyn_AvSetMmThreadCharacteristicsW(L"Pro Audio", &dwTaskIndex);
    }
    if (hAvrtHandle == NULL)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    }

    has_console = 0;
    hInput = GetStdHandle(STD_INPUT_HANDLE);
    if (hInput != NULL && hInput != INVALID_HANDLE_VALUE && GetConsoleMode(hInput, &mode))
    {
        has_console = 1;
    }

    write_position = 0;
    freebuf_index = 1;

    if (output_type == 2)
    {
        if (SUCCEEDED(IAudioRenderClient_GetBuffer(wasapi_render, (num_subbuffers - 2) * samples_per_call, (BYTE **)&audio_ptr1)))
        {
            memset(audio_ptr1, 0, (num_subbuffers - 2) * bytes_per_call);
            IAudioRenderClient_ReleaseBuffer(wasapi_render, (num_subbuffers - 2) * samples_per_call, 0);
        }
    }
    else if (output_type == 1)
    {
        if (DS_OK == IDirectSoundBuffer_Lock(pDirectSoundBuffer, 0, (num_subbuffers - 2) * bytes_per_call, &audio_ptr1, &audio_bytes1, &audio_ptr2, &audio_bytes2, 0))
        {
            memset(audio_ptr1, 0, audio_bytes1);
            if (audio_bytes2 != 0)
            {
                memset(audio_ptr2, 0, audio_bytes2);
            }
            write_position += audio_bytes1 + audio_bytes2;
            IDirectSoundBuffer_Unlock(pDirectSoundBuffer, audio_ptr1, audio_bytes1, audio_ptr2, audio_bytes2);
        }
    }
    else
    {
        for (index = 2; index < num_subbuffers; index++)
        {
            waveOutWrite(hWaveOut, &(wave_header[index]), sizeof(WAVEHDR));
        }
    }

    is_paused = 0;
    // pause pcm playback at the beginning
    if (output_type == 2 || output_type == 1)
    {
        is_paused = 1;
    }
    else
    {
        if (MMSYSERR_NOERROR == waveOutPause(hWaveOut))
        {
            is_paused = 1;
        }
    }

    if (is_paused)
    {
        _tprintf(_T("PCM playback paused\n"));
    }
    else
    {
        // if pausing doesn't work then set time of last written event as current time, so the next attempt to pause will be in 60 seconds
        last_written_time = timeGetTime();
    }

    midi_event_written = 0;

    if (has_console)
    {
        _tprintf(_T("Press 'Q' to quit...\n\n"));
    }

    while (!quit_program)
    {
        Sleep(10);

        if (has_console)
        {
            if (_kbhit())
            {
                int ch = _getch();
                if (ch == 'q' || ch == 'Q') break;
            }
        }

        if (midi_event_written)
        {
            midi_event_written = 0;

            // remember time of last written event
            last_written_time = timeGetTime();

            if (is_paused)
            {
                is_paused = 0;
                if (output_type == 2)
                {
                    IAudioClient_Start(wasapi_client);
                }
                else if (output_type == 1)
                {
                    IDirectSoundBuffer_Play(pDirectSoundBuffer, 0, 0, DSBPLAY_LOOPING);
                }
                else
                {
                    waveOutRestart(hWaveOut);
                }
                _tprintf(_T("PCM playback unpaused\n"));
            }
        }
        else
        {
            if (is_paused)
            {
                continue;
            }

            current_time = timeGetTime();
            // if more than 60 seconds elapsed from last written event, then pause pcm playback
            if (current_time - last_written_time > 60000)
            {
                if (output_type == 2)
                {
                    if (SUCCEEDED(IAudioClient_Stop(wasapi_client)))
                    {
                        is_paused = 1;
                    }
                }
                else if (output_type == 1)
                {
                    if (DS_OK == IDirectSoundBuffer_Stop(pDirectSoundBuffer))
                    {
                        is_paused = 1;
                    }
                }
                else
                {
                    if (MMSYSERR_NOERROR == waveOutPause(hWaveOut))
                    {
                        is_paused = 1;
                    }
                }

                if (is_paused)
                {
                    _tprintf(_T("PCM playback paused\n"));
                    continue;
                }
                else
                {
                    // if pausing doesn't work then set time of last written event as current time, so the next attempt to pause will be in 60 seconds
                    last_written_time = current_time;
                }
            }
        }

        if (output_type == 2)
        {
            buffer_padding = num_subbuffers * samples_per_call;
            IAudioClient_GetCurrentPadding(wasapi_client, &buffer_padding);

            for (; buffer_padding <= (num_subbuffers - 3u) * samples_per_call; buffer_padding += samples_per_call)
            {
                result = IAudioRenderClient_GetBuffer(wasapi_render, samples_per_call, (BYTE **)&audio_ptr1);

                render_subbuffer(subbuf_counter);

                if (SUCCEEDED(result))
                {
                    memcpy(audio_ptr1, &(midi_buffer[subbuf_counter * bytes_per_call]), bytes_per_call);
                    IAudioRenderClient_ReleaseBuffer(wasapi_render, samples_per_call, 0);
                }

                subbuf_counter = next_counter_value(subbuf_counter);
            }
        }
        else if (output_type == 1)
        {
            status = 0;
            IDirectSoundBuffer_GetStatus(pDirectSoundBuffer, &status);
            if (status & DSBSTATUS_BUFFERLOST)
            {
                if (DS_OK != IDirectSoundBuffer_Restore(pDirectSoundBuffer))
                {
                    continue;
                }

                if (DS_OK != IDirectSoundBuffer_Play(pDirectSoundBuffer, 0, 0, DSBPLAY_LOOPING))
                {
                    is_paused = 1;
                    continue;
                }
            }

            IDirectSoundBuffer_GetCurrentPosition(pDirectSoundBuffer, &play_cursor, &write_cursor);
            if (write_position <= play_cursor)
            {
                bytes_available = play_cursor - write_position;
            }
            else
            {
                bytes_available = (num_subbuffers * bytes_per_call) - (write_position - play_cursor);
            }

            for (; bytes_available >= 3 * bytes_per_call; bytes_available -= bytes_per_call)
            {
                result = IDirectSoundBuffer_Lock(pDirectSoundBuffer, write_position, bytes_per_call, &audio_ptr1, &audio_bytes1, &audio_ptr2, &audio_bytes2, 0);

                render_subbuffer(subbuf_counter);

                if (result == DS_OK)
                {
                    memcpy(audio_ptr1, &(midi_buffer[subbuf_counter * bytes_per_call]), audio_bytes1);
                    if (audio_bytes2 != 0)
                    {
                        memcpy(audio_ptr2, &(midi_buffer[subbuf_counter * bytes_per_call]) + audio_bytes1, audio_bytes2);
                    }
                }

                subbuf_counter = next_counter_value(subbuf_counter);
                write_position += audio_bytes1 + audio_bytes2;
                if (write_position >= num_subbuffers * bytes_per_call)
                {
                    write_position -= num_subbuffers * bytes_per_call;
                }

                if (result == DS_OK)
                {
                    IDirectSoundBuffer_Unlock(pDirectSoundBuffer, audio_ptr1, audio_bytes1, audio_ptr2, audio_bytes2);
                }
            }
        }
        else
        {
            while (next_counter_value(subbuf_counter) != freebuf_index)
            {
                render_subbuffer(subbuf_counter);

                wave_header[subbuf_counter].dwFlags &= ~(DWORD)WHDR_DONE;
                waveOutWrite(hWaveOut, &(wave_header[subbuf_counter]), sizeof(WAVEHDR));

                subbuf_counter = next_counter_value(subbuf_counter);
            }
        }
    };

    if (hAvrtHandle != NULL)
    {
        dyn_AvRevertMmThreadCharacteristics(hAvrtHandle);
    }

    if (run_in_tray && hWindowThread != NULL)
    {
        WaitForSingleObject(hWindowThread, INFINITE);
        CloseHandle(hWindowThread);
    }
}

#ifdef __cplusplus
extern "C"
#endif
int _tmain(int argc, _TCHAR *argv[])
{
    read_arguments(argc, argv);

    if (start_synth() < 0)
    {
        return 2;
    }

    if (open_pcm_output() < 0)
    {
        stop_synth();
        return 5;
    }

    if (open_midi_port() < 0)
    {
        close_pcm_output();
        stop_synth();
        return 6;
    }

    if (run_in_tray)
    {
        add_to_tray();
    }

    main_loop();

    close_midi_port();
    close_pcm_output();
    stop_synth();
    return 0;
}

