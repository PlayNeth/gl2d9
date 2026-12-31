// glideprobe: asks a Glide DLL everything gl2d9 has only read (3dfx's source) or taken from an emulator
// (MAME): what each call answers, and what the Voodoo draws, read back from its frame buffer. For
// 3dfx's own DLLs on a machine of the time (Windows 98, a Voodoo2), and for gl2d9's, whose answers are
// then compared line by line.
//
//   glideprobe [2] [3] [21]       everything of glide2x.dll, glide3x.dll, glide.dll (all three where not said)
//   glideprobe only 2 101 104     those sections of glide2x.dll
//   glideprobe check 2 <folder>   what <folder>\same.txt lists of glide2x.dll, against the answers there: a
//                                 test for gl2d9 (tests/voodoo2 has a Voodoo2's)
//
// Each section runs in a process of its own: one that crashes or hangs ends alone, which is said. The
// answers go to glide2.txt, glide3.txt and glide21.txt, added to: run again after the machine itself
// froze, it goes on after the section it froze in.
#include "glideprobe.h"

#include <io.h>

namespace {

// Where the answers go: a file for each DLL, beside the program; a check's, compared with those, another.
const char* const kChecking = "GLIDEPROBE_CHECKS";
const char* TheirName(int glide) { return glide == 3 ? "glide3.txt" : glide == 21 ? "glide21.txt" : "glide2.txt"; }
const char* OutName(int glide) {
    if (!GetEnvironmentVariableA(kChecking, nullptr, 0)) return TheirName(glide);
    return glide == 3 ? "check3.txt" : glide == 21 ? "check21.txt" : "check2.txt";
}

const Section* const kLists[] = {kApiSections, kChipSections, kTextureSections, kThreeSections};

const Section* Find(int number) {
    for (const Section* list : kLists)
        for (const Section* s = list; s->run; s++)
            if (s->number == number) return s;
    return nullptr;
}
int Bit(int glide) { return glide == 21 ? 1 : glide == 2 ? 2 : 4; }

// The section, in this process.
int Run(const Section* s) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    g_out = fopen(OutName(g_glide), "a");
    if (!g_out) return 3;
    setvbuf(g_out, nullptr, _IOFBF, 1 << 14);
    if (!Load()) {
        P("(%s: not loaded, %lu)\n", DllName(g_glide), GetLastError());
        fclose(g_out);
        return 0;
    }
    s->run();
    Close();
    fflush(g_out);
    fclose(g_out);
    ExitProcess(0);
}

void Note(int glide, const char* text) {
    if (FILE* f = fopen(OutName(glide), "a")) {
        fputs(text, f);
        fflush(f);
        _commit(_fileno(f));  // on the disk itself: the machine may freeze in the next section
        fclose(f);
    }
}

// Whether the file has this section already (finished, or started when the machine froze), and it isn't
// to be asked again (kAgain: once more only).
const char* const kAgain = "(asked again after a restart)";
bool Asked(int glide, int number) {
    char want[64], line[4096];
    snprintf(want, sizeof(want), "[Glide %d, section %d:", glide, number);
    FILE* const f = fopen(OutName(glide), "r");
    if (!f) return false;
    int times = 0;
    bool here = false, again = false;
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "[Glide ", 7)) {
            here = !strncmp(line, want, strlen(want));
            if (here) times++, again = false;
        } else if (here && !strncmp(line, kAgain, strlen(kAgain))) {
            again = true;
        }
    }
    fclose(f);
    return times && !(again && times < 3);
}

// Whether the section is at a call that starts Glide.
bool Starting() {
    for (const char* n : {"grGlideInit", "grSstQueryBoards", "grSstQueryHardware"})
        if (g_lastCall && !strcmp(g_lastCall, n)) return true;
    return false;
}

// The section in a process of its own. false: the Voodoo doesn't answer any more.
bool Start(int glide, const Section* s) {
    char exe[MAX_PATH], cmd[MAX_PATH + 48], note[256];
    snprintf(note, sizeof(note), "\n[Glide %d, section %d: %s]\n", glide, s->number, s->name);
    Note(glide, note);
    printf("Glide %s, part %d: %s\n", glide == 21 ? "2.1" : glide == 2 ? "2" : "3", s->number, s->name);
    fflush(stdout);
    note[0] = 0;
    bool hung = false, again = false;
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    // (By its name alone: Windows looks beside this program first, wherever that is.)
    const char* const slash = strrchr(exe, '\\');
    snprintf(cmd, sizeof(cmd), "\"%s\" section %d %d", slash ? slash + 1 : exe, glide, s->number);
    // (3dfx's logo at the opening only in the section that asks for it.)
    SetEnvironmentVariableA("FX_GLIDE_NO_SPLASH", s->number == 121 ? nullptr : "1");
    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    BOOL started = FALSE;
    for (int tries = 0; tries < 4 && !started; tries++) {  // (Wine refuses one now and then)
        if (tries) Sleep(500);
        started = CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    }
    if (!started) {
        snprintf(note, sizeof(note), "(could not be started: %lu)\n", GetLastError());
    } else {
        // Stopped when it has called and written nothing for a minute (a call that never returns), or after
        // six times what it should take.
        DWORD code = 0;
        const DWORD start = GetTickCount();
        DWORD movedAt = start;
        LONG seen = *g_beat;
        bool stuck = false;
        while (!stuck && WaitForSingleObject(pi.hProcess, 500) != WAIT_OBJECT_0) {
            const DWORD now = GetTickCount();
            if (*g_beat != seen) seen = *g_beat, movedAt = now;
            stuck = now - movedAt > (Starting() ? 30000u : 60000u) || now - start > DWORD(s->seconds) * 6000;
        }
        if (stuck) {
            hung = true, again = Starting();
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            snprintf(note, sizeof(note),
                     "\n(stopped after %lu seconds, the last %lu without an answer; the last call: %.63s)\n",
                     (GetTickCount() - start) / 1000, (GetTickCount() - movedAt) / 1000, g_lastCall ? g_lastCall : "?");
        } else if (GetExitCodeProcess(pi.hProcess, &code) && code) {
            snprintf(note, sizeof(note), "(ended early, exit code 0x%08lx)\n", code);
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    Note(glide, note);
    if (!hung) return true;
    // What starts Glide waits for the Voodoo to be idle, for ever once a program that used it was ended
    // in the middle: every section from here on would, or takes the whole machine with it. Only a restart of
    // the machine helps. A section that hung at the start itself found the Voodoo like that: asked again.
    snprintf(note, sizeof(note), "%s\n", kAgain);
    if (again) Note(glide, note);
    return false;
}

// ---------------------------------------------------------------- the check against answers kept

// A file's text and its lines, the empty ones left out and no spaces at their ends.
struct Lines {
    char* text = nullptr;
    char** at = nullptr;
    int count = 0;
    bool Read(const char* name) {
        FILE* const f = fopen(name, "rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        rewind(f);
        text = static_cast<char*>(malloc(size_t(size) + 1));
        const size_t got = text ? fread(text, 1, size_t(size), f) : 0;
        fclose(f);
        if (!text) return false;
        text[got] = 0;
        int most = 1;
        for (const char* c = text; *c; c++) most += *c == '\n';
        at = static_cast<char**>(calloc(size_t(most), sizeof(char*)));
        for (char* line = strtok(text, "\r\n"); at && line; line = strtok(nullptr, "\r\n")) {
            size_t n = strlen(line);
            while (n && line[n - 1] == ' ') line[--n] = 0;
            if (n) at[count++] = line;
        }
        return at != nullptr;
    }
    ~Lines() { free(at), free(text); }
    Lines() = default;
    Lines(const Lines&) = delete;
    Lines& operator=(const Lines&) = delete;
    // The section's line `n` (1: the first after its name), or null.
    const char* Line(int glide, int section, int n) const {
        char name[64];
        snprintf(name, sizeof(name), "[Glide %d, section %d:", glide, section);
        for (int i = 0; i < count; i++) {
            if (strncmp(at[i], name, strlen(name))) continue;
            for (int k = i + 1; k <= i + n && k < count; k++)
                if (!strncmp(at[k], "[Glide ", 7)) return nullptr;
            return i + n < count ? at[i + n] : nullptr;
        }
        return nullptr;
    }
};

// The colours of a line of Words or Cells ("name: 1234 5678*3"), 5-6-5: the next one, or -1 at the end.
struct Colors {
    const char* c;
    long color = 0, times = 0;
    // (Past the name: its last ": ".)
    explicit Colors(const char* line) : c(line) {
        for (const char* k = line; (k = strstr(k, ": ")) != nullptr; k += 2) c = k + 2;
    }
    long Next() {
        if (times > 0) return times--, color;
        char* end;
        color = strtol(c, &end, 16);
        if (end == c) return -1;
        if (*end == '*') times = strtol(end + 1, &end, 10) - 1;
        c = end;
        return color;
    }
};
// Whether two such lines have the same name and as many colours, each within a step of 5 bits.
bool Near(const char* a, const char* b) {
    Colors x(a), y(b);
    if (x.c - a != y.c - b || strncmp(a, b, size_t(x.c - a))) return false;
    for (;;) {
        const long p = x.Next(), q = y.Next();
        if (p < 0 || q < 0) return p == q;
        if (labs((p >> 11) - (q >> 11)) > 1 || labs((p >> 5 & 63) - (q >> 5 & 63)) > 2 || labs((p & 31) - (q & 31)) > 1)
            return false;
    }
}

// Each row of same.txt (a Glide, a section, and lines of it: "3 5-7") asked again and compared; after a ~
// lines of colours, which may be a step off.
int Check(int glide, const char* folder) {
    char name[MAX_PATH];
    Lines same, theirs;
    snprintf(name, sizeof(name), "%s\\same.txt", folder);
    bool there = same.Read(name);
    snprintf(name, sizeof(name), "%s\\%s", folder, TheirName(glide));
    there = there && theirs.Read(name);
    if (!there) return printf("FAIL: %s not there\n", name), 1;
    SetEnvironmentVariableA(kChecking, "1");  // (for the sections' processes too)
    DeleteFileA(OutName(glide));
    int wrong = 0, right = 0;
    for (int r = 0; r < same.count; r++) {
        char* row = same.at[r];
        if (*row == '#' || strtol(row, &row, 10) != glide) continue;
        const int number = int(strtol(row, &row, 10));
        const Section* const s = Find(number);
        if (!s) return printf("FAIL: no section %d\n", number), 1;
        Start(glide, s);
        Lines ours;
        ours.Read(OutName(glide));
        int differ = 0;
        bool step = false;
        while (*row) {
            for (; *row == ' ' || *row == '~'; row++) step = step || *row == '~';
            const int from = int(strtol(row, &row, 10));
            const int to = *row == '-' ? int(strtol(row + 1, &row, 10)) : from;
            if (!from) break;
            for (int n = from; n <= to; n++) {
                const char* const want = theirs.Line(glide, number, n);
                const char* const got = ours.Line(glide, number, n);
                if (want && got && (!strcmp(want, got) || (step && Near(want, got)))) {
                    right++;
                    continue;
                }
                if (differ++ < 5)
                    printf("  line %d\n    3dfx's: %.300s\n    here:   %.300s\n", n, want ? want : "(none)",
                           got ? got : "(none)");
            }
        }
        if (differ) printf("FAIL: %s: %d lines differ\n", s->name, differ);
        wrong += differ;
    }
    printf("%s: %d lines as 3dfx's DLL answered, %d not\n", wrong ? "FAIL" : "PASS", right, wrong);
    printf("== %d failures ==\n", wrong ? 1 : 0);
    return wrong ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    // (Beside the program, wherever it was started from.)
    char dir[MAX_PATH];
    GetModuleFileNameA(nullptr, dir, MAX_PATH);
    if (char* slash = strrchr(dir, '\\')) *slash = 0, SetCurrentDirectoryA(dir);
    // (The sections' beats, counted here and seen there: the same memory.)
    if (const HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, "glideprobe beats"))
        if (void* p = MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, 0))
            g_beat = static_cast<volatile LONG*>(p), g_lastCall = static_cast<char*>(p) + 64;
    if (argc == 4 && !strcmp(argv[1], "section")) {
        g_glide = atoi(argv[2]);
        const Section* const s = Find(atoi(argv[3]));
        return s ? Run(s) : 2;
    }
    if (argc == 4 && !strcmp(argv[1], "check")) return Check(atoi(argv[2]), argv[3]);
    if (argc > 3 && !strcmp(argv[1], "only")) {
        for (int i = 3; i < argc; i++)
            if (const Section* s = Find(atoi(argv[i])))
                if (!Start(atoi(argv[2]), s)) return 1;
        return 0;
    }
    for (const int glide : {2, 3, 21}) {
        bool asked = argc < 2;
        for (int i = 1; i < argc; i++) asked = asked || atoi(argv[i]) == glide;
        if (!asked) continue;
        char where[MAX_PATH];
        char* file;
        if (!SearchPathA(nullptr, DllName(glide), nullptr, MAX_PATH, where, &file)) {
            Note(glide, "No such DLL on this machine.\n");
            printf("%s: not on this machine\n", DllName(glide));
            continue;
        }
        // (The ones most likely to leave the Voodoo hanging last.)
        for (const bool last : {false, true})
            for (const Section* list : kLists)
                for (const Section* s = list; s->run; s++) {
                    const bool risky = s->number == 5 || s->number == 33 || s->number >= 108;
                    if (risky != last || !(s->glides & Bit(glide)) || Asked(glide, s->number)) continue;
                    if (Start(glide, s)) continue;
                    printf(
                        "\nThe Voodoo doesn't answer any more. Please restart the machine (86Box: Hard reset)\n"
                        "and open ask.bat again: it goes on from here.\n");
                    return 1;
                }
        Note(glide, "\nEnd of the probe.\n");
    }
    return 0;
}
