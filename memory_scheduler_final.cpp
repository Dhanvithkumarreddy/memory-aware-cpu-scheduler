#include <iostream>
#include <vector>
#include <deque>
#include <iomanip>
#include <string>
using namespace std;

struct Job {
    int arrival, pages;
    vector<int> refs;
};

enum State { NEW, READY, RUNNING, BLOCKED, SUSPENDED, DONE };
enum Policy { FCFS, RR, MEMORY };
enum Replacement { FIFO, LRU, OPTIMAL };

struct TLBEntry {
    int pid, page, frame, last;
};

string replacementName(Replacement policy) {
    if (policy == FIFO) return "FIFO";
    if (policy == LRU) return "LRU";
    return "Optimal*";
}

void invalidateTLB(vector<TLBEntry>& tlb, int pid, int page) {
    for (int i = (int)tlb.size() - 1; i >= 0; i--) {
        if (tlb[i].pid == pid && (page == -1 || tlb[i].page == page))
            tlb.erase(tlb.begin() + i);
    }
}

int lookupTLB(vector<TLBEntry>& tlb, int pid, int page, int time) {
    for (TLBEntry& entry : tlb) {
        if (entry.pid == pid && entry.page == page) {
            entry.last = time;
            return entry.frame;
        }
    }
    return -1;
}

void insertTLB(vector<TLBEntry>& tlb, int size, int pid, int page, int frame, int time) {
    if (size == 0) return;
    if ((int)tlb.size() == size) {
        int oldest = 0;
        for (int i = 1; i < size; i++) {
            if (tlb[i].last < tlb[oldest].last) oldest = i;
        }
        tlb.erase(tlb.begin() + oldest);
    }
    tlb.push_back({pid, page, frame, time});
}

struct PCB {
    Job job;
    State state = NEW;
    int pc = 0, readySince = 0, wake = 0, waiting = 0;
    int first = -1, finish = 0, faults = 0;
    vector<int> table;
    int suspendedAt = 0, suspendedTime = 0;
};

struct Frame {
    int pid = -1, page = -1, last = -1;
    bool pinned = false;
    int loaded = -1;
};

struct Result {
    string name;
    int elapsed, faults, switches, references;
    double waiting, turnaround, response, utilization, throughput;
    int hits, misses, overhead;
    double eat;
    int suspensions = 0, suspendedTime = 0;
};

string label(int i) {
    return "P" + to_string(i + 1);
}

void logEvent(bool trace, int time, string message) {
    if (trace)
        cout << "t=" << time << " " << message << '\n';
}

void enqueue(vector<PCB>& processes, deque<int>& ready, int i, int time) {
    processes[i].state = READY;
    processes[i].readySince = time;
    ready.push_back(i);
}

// Memory residency and aging determine the scheduling priority.
double score(const PCB& p, int time) {
    int resident = 0;
    for (int frame : p.table) {
        if (frame != -1)
            resident++;
    }
    return 10.0 * resident / p.job.pages + time - p.readySince;
}

int selectProcess(const vector<PCB>& p, const vector<Frame>& ram,
                  deque<int>& ready, int time, Policy policy) {
    int best = 0;
    if (policy == MEMORY) {
        for (int k = 1; k < (int)ready.size(); k++) {
            if (score(p[ready[k]], time) > score(p[ready[best]], time))
                best = k;
        }
    }

    // If every frame is reserved, let a completed page-in retry first.
    bool allPinned = true;
    for (const Frame& f : ram) {
        if (!f.pinned)
            allPinned = false;
    }
    if (allPinned) {
        for (int k = 0; k < (int)ready.size(); k++) {
            int i = ready[k];
            int frame = p[i].table[p[i].job.refs[p[i].pc]];
            if (frame != -1 && ram[frame].pinned) {
                best = k;
                break;
            }
        }
    }
    int selected = ready[best];
    ready.erase(ready.begin() + best);
    return selected;
}

// Optimal* uses each owner's future reference distance as an offline estimate.
// A true global OPT needs the future interleaved reference stream.
int nextUse(const PCB& p, int page) {
    for (int i = p.pc; i < (int)p.job.refs.size(); i++) {
        if (p.job.refs[i] == page) return i - p.pc;
    }
    return 1000000000;
}

int findFrame(const vector<Frame>& ram, const vector<PCB>& p,
              Replacement policy) {
    int victim = -1;
    for (int i = 0; i < (int)ram.size(); i++) {
        if (ram[i].pid == -1) return i;
    }
    for (int i = 0; i < (int)ram.size(); i++) {
        if (ram[i].pinned) continue;
        if (victim == -1) { victim = i; continue; }
        if (policy == FIFO && ram[i].loaded < ram[victim].loaded) victim = i;
        if (policy == LRU && ram[i].last < ram[victim].last) victim = i;
        if (policy == OPTIMAL &&
            nextUse(p[ram[i].pid], ram[i].page) >
            nextUse(p[ram[victim].pid], ram[victim].page)) victim = i;
    }
    return victim;
}

Result simulate(const vector<Job>& jobs, int capacity, int quantum,
                int latency, Policy policy, bool trace, Replacement replacement,
                int tlbSize, int switchCost, bool control = false, int threshold = 60, int window = 12) {
    vector<PCB> p;
    for (const Job& job : jobs) {
        PCB b;
        b.job = job;
        b.table.assign(job.pages, -1);
        p.push_back(b);
    }
    vector<Frame> ram(capacity);
    deque<int> ready;
    vector<TLBEntry> tlb;
    int hits = 0, misses = 0, overhead = 0;
    int t = 0, running = -1, previous = -1, slice = 0, finished = 0;
    deque<int> recent;
    int recentFaults = 0, suspensions = 0, suspended = -1;
    int lastControl = -window;
    int busy = 0, faults = 0, switches = 0, references = 0;
    string name = "Memory-aware";
    if (policy == FCFS) name = "FCFS";
    if (policy == RR) name = "Round Robin";
    name += " / " + replacementName(replacement);
    if (control) name += " + TC";

    while (finished < (int)p.size()) {
        for (int i = 0; i < (int)p.size(); i++) {
            if (p[i].state == NEW && p[i].job.arrival <= t)
                enqueue(p, ready, i, t);
            if (p[i].state == BLOCKED && p[i].wake <= t) {
                enqueue(p, ready, i, t);
                logEvent(trace, t, label(i) + " page-in complete");
            }
        }
        // Resume when enough frames are free, or no other process can run.
        int freeFrames = 0, active = 0, demand = 0;
        for (const Frame& f : ram) if (f.pid == -1) freeFrames++;
        for (const PCB& b : p) {
            if (b.state == READY || b.state == RUNNING || b.state == BLOCKED) {
                active++;
                demand += b.job.pages;
            }
        }
        if (suspended != -1 && (active == 0 ||
            (t - lastControl >= window && freeFrames >= p[suspended].job.pages))) {
            p[suspended].suspendedTime += t - p[suspended].suspendedAt;
            enqueue(p, ready, suspended, t);
            logEvent(trace, t, label(suspended) + " resumed");
            suspended = -1;
            lastControl = t;
            recent.clear();
            recentFaults = 0;
        }
        // High recent fault rate plus memory pressure suggests thrashing.
        if (control && suspended == -1 && active > 1 && demand > capacity &&
            freeFrames == 0 && (int)recent.size() == window &&
            100 * recentFaults >= threshold * window && t - lastControl >= window) {
            int victim = -1, most = 0;
            for (int k = 0; k < (int)ready.size(); k++) {
                int id = ready[k], count = 0;
                bool pinned = false;
                for (const Frame& f : ram) if (f.pid == id) {
                    count++;
                    if (f.pinned) pinned = true;
                }
                if (!pinned && count > most) { most = count; victim = k; }
            }
            if (victim != -1) {
                suspended = ready[victim];
                ready.erase(ready.begin() + victim);
                PCB& b = p[suspended];
                b.waiting += t - b.readySince;
                b.state = SUSPENDED;
                b.suspendedAt = t;
                for (Frame& f : ram) if (f.pid == suspended) f = Frame{};
                for (int& entry : b.table) entry = -1;
                invalidateTLB(tlb, suspended, -1);
                suspensions++;
                lastControl = t;
                logEvent(trace, t, "Possible thrashing: suspended " + label(suspended));
                recent.clear();
                recentFaults = 0;
            }
        }
        if (running != -1 && policy != FCFS && slice >= quantum) {
            enqueue(p, ready, running, t);
            running = -1;
        }
        if (running == -1 && !ready.empty()) {
            running = selectProcess(p, ram, ready, t, policy);
            PCB& b = p[running];
            b.state = RUNNING;
            slice = 0;
            if (previous != -1 && previous != running) {
                switches++;
                overhead += switchCost;
                logEvent(trace, t, "context switch, cost " + to_string(switchCost));
                t += switchCost;
                // Admit arrivals and completed page-ins during the switch.
                for (int tick = t - switchCost + 1; tick <= t; tick++) {
                    for (int j = 0; j < (int)p.size(); j++) {
                        if ((p[j].state == NEW && p[j].job.arrival <= tick) ||
                            (p[j].state == BLOCKED && p[j].wake <= tick))
                            enqueue(p, ready, j, tick);
                    }
                }
            }
            b.waiting += t - b.readySince;
            previous = running;
            if (b.first == -1)
                b.first = t;
            logEvent(trace, t, "dispatch " + label(running));
        }
        if (running == -1) {
            logEvent(trace, t, "CPU idle");
            t++;
            continue;
        }

        int i = running;
        PCB& b = p[i];
        int page = b.job.refs[b.pc];
        int f = b.table[page];
        if (f == -1) {
            int victim = findFrame(ram, p, replacement);
            if (victim == -1) {
                enqueue(p, ready, i, t);
                running = -1;
                logEvent(trace, t, label(i) + " waits for an available frame");
                t++;
                continue;
            }
            recent.push_back(1);
            recentFaults++;
            if ((int)recent.size() > window) { recentFaults -= recent.front(); recent.pop_front(); }
            faults++;
            b.faults++;
            misses++;
            if (ram[victim].pid != -1) {
                int owner = ram[victim].pid;
                int oldPage = ram[victim].page;
                logEvent(trace, t, replacementName(replacement) + " evicts " + label(owner) + ":page " + to_string(oldPage));
                p[owner].table[oldPage] = -1;
                invalidateTLB(tlb, owner, oldPage);
            }
            ram[victim] = {i, page, t, true, t};
            b.table[page] = victim;
            b.state = BLOCKED;
            b.wake = t + latency;
            running = -1;
            logEvent(trace, t, label(i) + " page fault on page " + to_string(page)
                     + ", blocked until " + to_string(b.wake));
            t++;
            continue;
        }

        // PID-tagged TLB entries survive context switches.
        if (lookupTLB(tlb, i, page, t) != -1) {
            hits++;
            logEvent(trace, t, label(i) + " TLB hit");
        } else {
            misses++;
            insertTLB(tlb, tlbSize, i, page, f, t);
            logEvent(trace, t, label(i) + " TLB miss, page table lookup");
        }
        // A successful page access consumes one CPU time unit.
        if (!ram[f].pinned) {
            recent.push_back(0);
            if ((int)recent.size() > window) { recentFaults -= recent.front(); recent.pop_front(); }
        }
        ram[f].pinned = false;
        ram[f].last = t;
        b.pc++;
        busy++;
        references++;
        slice++;
        logEvent(trace, t, label(i) + " executes page " + to_string(page)
                 + " in frame " + to_string(f));
        if (b.pc == (int)b.job.refs.size()) {
            b.state = DONE;
            invalidateTLB(tlb, i, -1);
            b.finish = t + 1;
            finished++;
            running = -1;
            for (Frame& frame : ram) {
                if (frame.pid == i)
                    frame = Frame{};
            }
            for (int& entry : b.table)
                entry = -1;
            logEvent(trace, t, label(i) + " terminated");
        }
        t++;
    }

    double w = 0, ta = 0, r = 0;
    int suspendedTime = 0;
    if (trace)
        cout << "\nPID   Waiting   Turnaround   Response   Faults\n";
    for (int i = 0; i < (int)p.size(); i++) {
        PCB& b = p[i];
        int turn = b.finish - b.job.arrival;
        int resp = b.first - b.job.arrival;
        w += b.waiting;
        suspendedTime += b.suspendedTime;
        ta += turn;
        r += resp;
        if (trace)
            cout << left << setw(6) << label(i) << setw(10) << b.waiting
                 << setw(13) << turn << setw(11) << resp << b.faults << '\n';
    }
    double n = p.size();
    return {name, t, faults, switches, references, w/n, ta/n, r/n,
            100.0*busy/t, n/t, hits, misses, overhead,
            // Translation estimate for resident accesses only: TLB 10 ns, RAM 100 ns.
            tlbSize == 0 ? 200.0 : (110.0*hits + 210.0*(misses-faults))/references, suspensions, suspendedTime};
}

void printResults(const vector<Result>& results) {
    cout << fixed << setprecision(2) << left;
    cout << '\n' << setw(27) << "Policy" << setw(9) << "Faults"
         << setw(10) << "Fault %" << setw(10) << "Avg wait"
         << setw(11) << "Avg turn" << setw(10) << "Avg resp"
         << setw(10) << "CPU %" << setw(10) << "Switches"
         << setw(10) << "Elapsed" << setw(12) << "Throughput" << setw(10) << "TLB hits" << setw(12) << "TLB misses" << setw(10) << "Hit %" << setw(12) << "Switch cost" << "EAT(ns)   Suspends   Susp.time\n";
    for (const Result& r : results) {
        cout << setw(27) << r.name << setw(9) << r.faults
             << setw(10) << 100.0*r.faults/r.references
             << setw(10) << r.waiting << setw(11) << r.turnaround
             << setw(10) << r.response << setw(10) << r.utilization
             << setw(10) << r.switches << setw(10) << r.elapsed
             << setw(12) << r.throughput << setw(10) << r.hits
             << setw(12) << r.misses << setw(10) << 100.0*r.hits/(r.hits+r.misses)
             << setw(12) << r.overhead << setw(10) << r.eat << setw(11) << r.suspensions << r.suspendedTime << '\n';
    }
}

int main() {
    vector<Job> jobs = {
        {0, 3, {0,1,0,2,0,1,0,2}},
        {0, 3, {0,1,2,0,1,2}},
        {2, 2, {0,1,0,1,0,1}}
    };
    int frames = 4, quantum = 2, latency = 3;
    int tlbSize = 2, switchCost = 1;
    Replacement replacement = LRU;
    bool control = false;
    int threshold = 60, window = 12;
    cout << "Memory-Aware CPU Scheduler\n";
    while (true) {
        cout << "\n1. Enter workload\n2. Configure memory and timing\n"
             << "3. Run FCFS\n4. Run Round Robin\n5. Run Memory-aware\n"
             << "6. Compare CPU schedulers\n7. Exit\n8. Configure replacement, TLB and switch cost\n9. Compare all 9 combinations\n10. Configure thrashing control\n11. Compare control OFF vs ON\nChoice: ";
        int choice;
        if (!(cin >> choice) || choice == 7)
            break;
        if (choice == 1) {
            int n;
            cout << "Number of processes (1-100): ";
            if (!(cin >> n)) return 1;
            if (n < 1 || n > 100) {
                cout << "Invalid count\n";
                continue;
            }
            vector<Job> input;
            for (int i = 0; i < n; i++) {
                Job j;
                int burst;
                cout << "P" << i+1 << " arrival, virtual pages, CPU burst: ";
                if (!(cin >> j.arrival >> j.pages >> burst)) return 1;
                if (j.arrival < 0 || j.arrival > 100000 || j.pages < 1 ||
                    j.pages > 10000 || burst < 1 || burst > 10000) {
                    cerr << "Invalid workload\n";
                    return 1;
                }
                cout << "Enter " << burst << " page references (0 to " << j.pages-1 << "): ";
                for (int k = 0; k < burst; k++) {
                    int x;
                    if (!(cin >> x) || x < 0 || x >= j.pages) {
                        cerr << "Invalid page\n";
                        return 1;
                    }
                    j.refs.push_back(x);
                }
                input.push_back(j);
            }
            jobs = input;
        } else if (choice == 2) {
            int f, q, l;
            cout << "Frames, quantum, page fault latency: ";
            if (!(cin >> f >> q >> l)) return 1;
            if (f < 1 || f > 10000 || q < 1 || q > 10000 || l < 1 || l > 10000)
                cout << "Use values between 1 and 10000\n";
            else {
                frames = f;
                quantum = q;
                latency = l;
            }
        } else if (choice >= 3 && choice <= 5) {
            Policy policy = static_cast<Policy>(choice - 3);
            printResults({simulate(jobs, frames, quantum, latency, policy, true, replacement, tlbSize, switchCost, control, threshold, window)});
        } else if (choice == 6) {
            vector<Result> results;
            for (Policy policy : {FCFS, RR, MEMORY})
                results.push_back(simulate(jobs, frames, quantum, latency, policy, false, replacement, tlbSize, switchCost, control, threshold, window));
            printResults(results);
        } else if (choice == 8) {
            int r, size, cost;
            cout << "Replacement (0 FIFO, 1 LRU, 2 Optimal*), TLB size, switch cost: ";
            if (!(cin >> r >> size >> cost)) return 1;
            if (r < 0 || r > 2 || size < 0 || size > 10000 || cost < 0 || cost > 10000)
                cout << "Invalid configuration\n";
            else {
                replacement = static_cast<Replacement>(r);
                tlbSize = size;
                switchCost = cost;
            }
        } else if (choice == 9) {
            vector<Result> results;
            for (Replacement r : {FIFO, LRU, OPTIMAL}) {
                for (Policy policy : {FCFS, RR, MEMORY})
                    results.push_back(simulate(jobs, frames, quantum, latency, policy, false, r, tlbSize, switchCost, control, threshold, window));
            }
            printResults(results);
            cout << "Optimal* is a per-process lookahead approximation, not global OPT.\n";
        } else if (choice == 10) {
            int enabled, rate, length;
            cout << "Enable (0/1), fault threshold percent, reference window: ";
            if (!(cin >> enabled >> rate >> length)) return 1;
            if (enabled < 0 || enabled > 1 || rate < 1 || rate > 100 || length < 2 || length > 10000)
                cout << "Invalid configuration\n";
            else { control = enabled; threshold = rate; window = length; }
        } else if (choice == 11) {
            vector<Result> results;
            for (Policy policy : {FCFS, RR, MEMORY}) {
                results.push_back(simulate(jobs, frames, quantum, latency, policy, false, replacement, tlbSize, switchCost, false, threshold, window));
                results.push_back(simulate(jobs, frames, quantum, latency, policy, false, replacement, tlbSize, switchCost, true, threshold, window));
            }
            printResults(results);
        } else {
            cout << "Invalid choice\n";
        }
    }
}
