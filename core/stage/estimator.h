// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Estimated layer's solve (DESIGN.md 3.2): where the mix puts each part, from the
// parts' spectra and the mix's, with no routing information. The model, ported from a Python
// reference that is not part of this repository:
//
//   Per narrow band (the bins of one of the 8 bands grouped by a width of about a quarter of the
//   bin's index, at most 18 bins: some 60 of them) and side of the mix, the mix is every part's
//   left and right through complex filters. They hold faders, pans, crossfeed, polarity,
//   mid/side, wideners and the phase of whatever lies after the Node. Per narrow band one complex
//   Gram matrix over every part's left and right, sum over the sent bins of conj(x_i) x_j, with
//   forgetting (4 s), and per side the vector against the mix; frames are put in eight at a time,
//   the narrow bands in eight groups taking turns (one group's eight frames a frame).
//   Twice a second, per narrow band, least squares on columns scaled to unit power, pulled toward
//   the last answer (1e-3) and, for a part with little data, toward the path's shape (1e-5 of
//   the mean part power); one complex Cholesky serves both sides; any gain capped at +30 dB.
//   With many parts that free answer fits what it was made from and not what comes next, so it is
//   judged by sound it has not seen: every batch of frames is first held against the last free
//   answer and the last path's shape, and then put into the sums. Per band, the answer in use
//   is the mix of the two that has left least of such frames over the memory.
//
//   The path's shape cannot cancel: one complex transfer per narrow band and side shared by every
//   part (the mix's own path), times real, non-negative gains per band and side, with crossfeed in
//   a DAW's shape: a 2x2 matrix per part that does not depend on frequency (the fader with the pan,
//   the width or dual pan), then a gain per band and side. Those gains are solved on the Gram
//   summed into the 8 bands with the path divided out, as non-negative least squares.
//
//   Per frame, one time shift of the mix, found against the filters' prediction above 1 kHz on a
//   grid of an eighth of a sample within 8 samples and refined by a parabola, is undone before
//   the frame is put in (tape flutter, or a constant latency, after every Node); none where it
//   does not clearly beat no shift.
//
//   The fast gain (on with the normal and fast responses): per side, band and part, a real gain
//   on the part as filtered, the filters' level divided out, from sums with a 1 s memory, so a
//   fader ride is followed while the filters keep the long memory. A part leaves its slow level
//   only as far as moving it alone explains ten times what one unknown would by chance. It is
//   solved on its own, twice a second, whatever the whole solve's pace: with many parts the whole
//   solve takes longer than that on the analysis thread's share, and a ride is still followed.
//
//   Each part's power in the mix per band and side: the band's filters as a 2x2 matrix per side
//   (averaged over its narrow bands, weighted by the part's own power there) on the part's exact
//   band sums. The share no Node explains: what the filters leave of the mix over the memory.
//
//   Each part's confidence: how far its answer stands on the data rather than on the pulls, per
//   narrow band and side, weighted by its power in the mix there. A column's pull against the data
//   is read on the column with the one other part's column most like it (the inverse of their 2x2
//   Gram, scaled, with both pulls): a quiet column, or one nearly the same as another part's, leans
//   on the pull. Of what a part lacks, the share owed to that other part is its split's doubt: two
//   parts nearly the same sound are told apart by the pull alone. It changes slowly, and is read at
//   every fourth solve (read at every one, it added some 4 % to the analysis's time at 64 parts).
//
//   Each frame, each sounding part's sound in the mix per sent bin (its filters and fast gain) is
//   kept: the detector (core/stage/detector) weighs the mix against their sum, and with a tap (a
//   Node after the master's processing, core/stage/tap) each is carried through the processing's
//   transfer, so that the analysis can show the parts as heard after it.
//
//   How far each part's level can be off (Check), in dB, K-weighted: over the last 2 s, what is left
//   of the mix that is the part's own sound again (a level too low or too high), how sure that
//   reading is, and how fast it moves from frame to frame (a gain no one answer can follow); at
//   the last solve, how far its level could move by chance alone with every other part free to
//   take up the difference, and how far the answer in use stands from the path's shape.
//
//   A part that other parts explain (R squared 0.98, at least two of them) is found to be a bus,
//   for good, and leaves the solve: looked for after 2 s, then every 5 s, past 64 parts every 5 s
//   times (parts / 64) squared, the look's cost growing with about that square.
//
// Plain arithmetic, no link: the analyzer feeds it frames, tools/est_replay feeds it files.
// It allocates when parts come and go, never per frame once grown.

#pragma once

#include "core/measure/records.h"
#include "core/stage/detector.h"
#include "core/stage/gram.h"
#include "core/stage/nnls.h"
#include "core/stage/tap.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace MixDome {

struct EstimatorSettings
{
    double tau = 4.0;              // the filters' memory (forgetting time constant), s
    double solveSeconds = 0.5;     // time between solves
    double mu = 1e-3;              // pull toward the last answer, relative to unit power
    double muPrior = 1e-5;         // pull toward the path's shape, relative to the mean part power
    double gainMaxDb = 30.0;       // cap on any gain
    double bandShare = 0.24;       // a narrow band's width, a share of its first bin's index,
    int bandMaxBins = 18;          // at most this many bins
    bool shift = true;             // the mix's time shift, found and undone per frame
    double shiftMin = 0.002;       // taken where it beats no shift by this share of its match
    bool fast = true;              // the fast gain at the start (setFast turns it on and off)
    double fastSeconds = 1.0;      // its memory, s
    double fastEvidence = 10.0;    // a part leaves its slow level only beyond this many times chance
    double fastPull = 0.0;         // a pull toward the slow level, relative to unit power
    int batchFrames = 8;           // frames put into the Gram at once
    int confidenceEvery = 4;       // the confidence read at every this many solves (and at the first after parts come or go)
    double busR2 = 0.98;           // a part explained this well by others is a bus
    double busFirstSeconds = 2.0;  // the first look for buses
    double busEverySeconds = 5.0;  // and every so often after it,
    int busScaleParts = 64;        // times (parts / this) squared past this many parts
    bool detectBuses = true;
    bool detect = true;            // the detector (core/stage/detector) and each part's check fed every frame
    double checkSeconds = 2.0;     // the check's window, s
};

class Estimator
{
public:
    Estimator () noexcept;
    // Everything let go, as just made (not configured): what a caller does when a call failed
    // halfway (memory refused), so that nothing half made is used again.
    void clear () noexcept;
    // the way of the heaviest arithmetic this machine runs (core/stage/gram.h)
    const char* kernelName () const noexcept;

    // What the frames carry (FrameRecord: size, binStep, binCount at a sample rate; firstBin the
    // first bin at or above 20 Hz, the even half's: an odd frame's is one more, records.h).
    // Clears every part and all history.
    void configure (double sampleRate, uint32_t frameSize, uint32_t firstBin, uint32_t binStep, uint32_t binCount,
                    const EstimatorSettings& settings = {});
    bool configured () const noexcept { return binCount_ > 0; }
    double frameRate () const noexcept { return fps_; }
    uint32_t binCount () const noexcept { return binCount_; }
    int narrowBands () const noexcept { return nbCount_; }

    // The parts, by a key of the caller's (a slot). A new part starts with no history and its own
    // channels at gain 1; removing one keeps the others' history.
    int add (uint32_t key);
    void remove (uint32_t key);
    int find (uint32_t key) const noexcept;
    int parts () const noexcept { return static_cast<int> (keys_.size ()); }
    uint32_t key (int i) const noexcept { return keys_[static_cast<size_t> (i)]; }

    // The user's roles: a part marked a bus leaves the solve; a part
    // the user says is a part is never taken for a bus by the detection.
    void setUserBus (int i, bool on) noexcept;
    void setUserPart (int i, bool on) noexcept;

    // The fast gain on or off (on: the normal and fast responses). Turned on, it starts from the
    // filters' own level with no history.
    void setFast (bool on);
    bool fast () const noexcept { return fastOn_; }

    // One frame of the mix and each part's frame of the same moment, in the order of the parts
    // (nullptr: silent, no frame). Each spectrum: binCount x 4 floats, Re L, Im L, Re R, Im R.
    // half: which half of the bins they carry (1 for a frame with kFlagOtherHalf), all the same.
    // tap: the frame of the same moment of the Node after the master's processing (nullptr: none;
    // used while the tap is on).
    void addFrame (const float* const* parts, const float* mix, int half = 0, const float* tap = nullptr);

    // The master tap: on, the processing's transfer is measured from each tap frame and each
    // sounding part's sound carried through it (after ()); turned on, it starts with no history.
    void setTap (bool on) noexcept;
    bool tapOn () const noexcept { return tapOn_; }
    const Tap& tap () const noexcept { return tap_; }
    // The last frame: its half, and whether a tap frame came with it
    int lastHalf () const noexcept { return lastHalf_; }
    bool lastHadTap () const noexcept { return lastTap_; }
    // Part i's sound in the mix in the last frame, per sent bin: binCount x 4 floats (side L re, im,
    // side R re, im; the filters in use and the fast gain); nullptr when it did not sound in it
    const float* contribution (int i) const noexcept;
    // and through the tap's transfer: per sent bin, side L's power, side R's, their cross (Re);
    // nullptr when it did not sound or no tap frame came
    const float* after (int i) const noexcept;
    // The detector, fed every frame (with the setting on)
    const Detector& detector () const noexcept { return detector_; }
    uint64_t frames () const noexcept { return frames_; }
    // The frame just added ends a solve period (every 12 frames at 48 kHz): solve now.
    bool solveDue () const noexcept { return frames_ > 0 && frames_ % static_cast<uint64_t> (solveEvery_) == 0; }

    // A whole solve: the look for buses when due, whole, then the rest (as the reference does).
    void solveAll ();
    // The same, a piece at a time (the analysis thread spreads it over its steps): the frames
    // waiting, a group of narrow bands at a time, then the path's gains, side by side and band by
    // band, then the filters a narrow band at a time, then the powers. True when a whole solve has just been finished. A look for buses
    // that is due is begun at a solve's start (the Gram's blocks as they stand, a piece of its own)
    // and goes on in lookStep, a part per call, beside the solves that follow (without this, at
    // 256 parts a look is some 0.6 s of work, which held the solves up for 15 s at the analysis
    // thread's share); what it finds leaves the solve that starts after it ends.
    bool solveStep ();
    bool solving () const noexcept { return phase_ != 0; }
    void lookStep ();
    bool looking () const noexcept { return looking_; }
    // where a solve under way stands (0 none, 1 the frames waiting, 2 to 5 the path's gains, 6 the
    // filters, 7 the powers): for measuring
    int solvePhase () const noexcept { return phase_; }

    // The fast gain's solve (with the fast gain on), a piece at a time: its sums as they stand and
    // the parts the whole solve keeps, then a side and band a call. True when it has just been
    // finished. Due when a whole solve is (solveDue), and taken before the whole solve's pieces;
    // solveAll ends with a whole one, as the reference solves both at once. Parts that come or go,
    // or the fast gain turned off, end one under way.
    bool fastStep ();
    bool fastSolving () const noexcept { return fastPhase_ != 0; }
    int fastSolves () const noexcept { return fastSolves_; }

    bool foundBus (int i) const noexcept { return found_[static_cast<size_t> (i)] != 0; }
    bool inSolve (int i) const noexcept { return found_[static_cast<size_t> (i)] == 0 && userBus_[static_cast<size_t> (i)] == 0; }
    bool mono (int i) const noexcept { return mono_[static_cast<size_t> (i)] != 0; }
    int solves () const noexcept { return solves_; }
    // sums started again because they held a value that is not a number (a narrow band's, or a
    // side and band's of the fast gain): for tests
    int cleared () const noexcept { return cleared_; }

    // Part i's way into side (0, 1) in band b, as a power: out = {from its left, from its right,
    // their cross}, so that its power there is out[0] L + out[1] R + 2 out[2] cross from its own
    // band sums (with real gains a and b: a^2, b^2, a b). The fast gain included.
    void power (int i, int side, int band, double out[3]) const noexcept;

    // Part i as heard, from its own band sums ({left, right, cross} per band, any weighting:
    // plain, log2 f or K): out = {side L, side R, cross between the sides}.
    void heard (int i, const double (*bandSums)[3], double out[3]) const noexcept;
    // The same for one band
    void heardBand (int i, int band, const double sums[3], double out[3]) const noexcept;

    // How much of the mix the parts explain, side and band, at the last solve: 1 - what the
    // filters leave over the memory, over the mix's power there, from 0 to 1.
    double explained (int side, int band) const noexcept { return fit_[static_cast<size_t> (side * kBands + band)]; }
    // The mix's power per side and band over the memory (the sent bins), at the last solve
    double mixPower (int side, int band) const noexcept { return mixPow_[static_cast<size_t> (side * kBands + band)]; }
    // The share of the mix's power no Node explains, over the memory, at the last solve (0 to 1)
    double unexplained () const noexcept { return unexplained_; }
    // The mix's time shift found for the last frame, in samples (0: none)
    double shift () const noexcept { return shift_; }

    // Part i's confidence at the last solve that read it, 0 to 1 (0: not in it, or no sound in it
    // yet); of what it lacks, the share owed to another part whose sound is nearly the same (the
    // split's doubt, 0 to 1); and that part (-1: none). Unknown (0, 0, -1) from a part's coming or
    // going to the next solve, which reads it.
    double confidence (int i) const noexcept { return i >= 0 && static_cast<size_t> (i) < conf_.size () ? conf_[static_cast<size_t> (i)] : 0.0; }
    double splitDoubt (int i) const noexcept { return i >= 0 && static_cast<size_t> (i) < split_.size () ? split_[static_cast<size_t> (i)] : 0.0; }
    int sharesWith (int i) const noexcept { return i >= 0 && static_cast<size_t> (i) < partner_.size () ? partner_[static_cast<size_t> (i)] : -1; }

    // How far off part i's level can be, dB (see above). ready: it has sounded within the window,
    // and a whole solve has been made since it came.
    struct Check
    {
        bool ready = false;
        double off = 0.0;    // the mean error read (its size)
        double spread = 0.0; // that reading's standard error
        double chance = 0.0; // the level's own, at the last solve
        double move = 0.0;   // the error's movement from frame to frame, root mean square
        double apart = 0.0;  // the answer in use against the path's shape
    };
    Check check (int i) const noexcept;

    // the next solve reads every part's confidence, whenever it was last read
    void readConfidence () noexcept { confWanted_ = true; }

    // the bytes held for the parts there are now (the Gram, the frames put in at once, the sums)
    size_t memoryBytes () const noexcept;

private:
    static constexpr int kTaus = 129; // the shift's grid: -8 to 8 samples in eighths

    size_t dim () const noexcept { return 2 * keys_.size (); }
    // The Gram of a narrow band, packed: for each column r, the places from the first column of
    // its part's 2x2 block on (a part against itself and the parts after it); the rest is the
    // conjugate. Entries per narrow band: parts x (2 parts + 2).
    size_t packedSize () const noexcept { return keys_.size () * (2 * keys_.size () + 2); }
    size_t rowAt (size_t r) const noexcept
    {
        const size_t m = dim (), p = r / 2;
        return 2 * p * m - 2 * p * (p ? p - 1 : 0) + (r % 2) * (m - 2 * p);
    }
    size_t at (size_t r, size_t c) const noexcept { return rowAt (r) + c - 2 * (r / 2); }
    // the Gram's entry (i, j) of narrow band q, any order
    void entry (int q, size_t i, size_t j, double& re, double& im) const noexcept;
    // the fast sums' Gram of a side and band, packed (upper triangle, row by row)
    size_t fastAt (size_t i, size_t j) const noexcept { return i * keys_.size () - i * (i ? i - 1 : 0) / 2 + (j - i); }

    void resize (size_t oldParts, int removed);
    void sizeBatch ();
    // every group's frames waiting into the sums; one group's (false: it had none)
    void flushBatch ();
    bool flushGroup (int g);
    // narrow band q's frames waiting (rows y, rowOfCol_), not yet in the sums, against the two
    // last answers; how much of the free one to take in band b: 0 the path's shape alone, 1 all of it
    void scoreBand (size_t q, const float* y, int cap, int len, double keep);
    double freeShare (int b) const noexcept;
    // side c, band b: each part's share of its level's chance error, from the band's Gram (m parts of idx_)
    void chanceBand (int c, int b, const double* gram, int m);
    // the fast gain's frames waiting (fb_): room for the parts there are now while the fast gain is
    // on, none while it is off; put in; let go unput (the sums start again)
    void sizeFast ();
    void flushFast ();
    void flushFastBand (int b);
    void clearFast ();
    void filterParts (const float* const* parts, int half, bool keep);
    // the detector's frame, from the parts' sound kept (contrib_) and the mix as aligned (mixS_)
    void detectFrame (int half);
    // the tap's frame, and each sounding part carried through its transfer
    void tapFrame (const float* mix, const float* tap, int half);
    double findShift (const float* mix, int half);
    void addFast (int half);
    void refreshPatterns ();
    void prepareSolve ();
    void solveSide (int side);
    void solveBand (int side, int band);
    void startFilters ();
    void solveNarrow (int q);
    void finishSolve ();
    // the fast gain of side and band sb (side * kBands + band)
    void fastSide (int sb);
    // sums that hold a value that is not a number start again: the narrow bands' (at a solve's
    // start), the fast gain's (at its end)
    void clearSick ();
    void clearSickFast ();
    void lookForBus (int j);
    void finishBusLook ();
    // the real Gram of band b, each narrow band weighted by w (nullptr: 1), into m (dim x dim, the
    // kept blocks only)
    void bandGram (int b, const double* w, double* m) const;
    // x^H A x (real, A being Hermitian) over the columns cols (ascending; x on them: m complex
    // values, interleaved), narrow band q
    double quad (int q, const double* x, const int* cols, size_t m) const noexcept;
    // the reference's _nnls_reg: least squares, non-negative, on columns scaled to unit power, with the
    // two pulls (and wAdd, a pull of its own toward gp); m: n x n (overwritten), v: n; g0 the last
    // answer, gp the prior; capped at gainMax_ if cap; out g
    void regularised (double* m, const double* v, int n, const double* g0, const double* gp, double* g, double wAdd = 0.0,
                      bool cap = true);
    // the reference's _explained: non-negative regression of column j on `others` in the n x n Gram m;
    // R squared and how many others carry 5 % or more of it
    void explain (const double* m, int n, int j, const std::vector<int>& others, double& r2, int& members);

    EstimatorSettings settings_;
    double fps_ = 0.0, lambda_ = 0.0, lambdaFast_ = 0.0, gainMax_ = 0.0, sampleRate_ = 0.0;
    uint32_t binCount_ = 0, binStep_ = 2, firstBin_ = 0, frameSize_ = 0;
    int solveEvery_ = 12, busFirst_ = 0, busEvery_ = 0;
    int bandLo_[2][kBands] {}, bandHi_[2][kBands] {}; // sent-bin ranges, per half
    int nbCount_ = 0;
    std::vector<int> nbBand_;                  // per narrow band, its band
    std::vector<int> nbLo_[2], nbHi_[2];       // per half and narrow band, its sent bins
    std::vector<int> nbOfSlot_[2];             // per half and sent bin, its narrow band (-1 outside)
    int validEnd_[2] {};                       // per half, the sent bins below 20 kHz end here
    int shiftLo_[2] {};                        // per half, the first sent bin at or above 1 kHz
    std::vector<float> shiftE_[2];            // per half: per shift and bin from shiftLo_, its turn (Re, Im)
    double slotTurn_[2][2] {};                 // per half: the first bin's frequency over the rate, the step's

    std::vector<uint32_t> keys_;
    std::vector<char> userBus_, userPart_, found_, mono_, keep_;

    // the sums, per narrow band
    std::vector<float> are_, aim_;             // the Gram, packed, narrow band after narrow band
    std::vector<double> v_;                    // per side and narrow band, dim complex (Re, Im)
    std::vector<double> yy_;                   // per side and narrow band, the mix's power
    // the last solve's two answers, per side and narrow band dim complex: the path's shape and the
    // free one (the next solve's as it makes them), and what each left of the frames since, over the
    // memory: per side and narrow band {the path's, the free one's, their product}
    std::vector<double> shape_, free_, shapeNext_, freeNext_, unseen_;
    std::vector<double> cnt_;                  // per narrow band, the observations' weight

    // the filters in use, per side and narrow band, dim complex; and as filterParts takes them
    std::vector<double> h_, hNext_;
    std::vector<float> hPat_, zScale_;
    // the path: per side and narrow band its transfer (complex), its shape per column (complex)
    std::vector<double> tp_, hp_;
    std::vector<double> g_[2 * kBands];         // the path's gains per side and band, dim
    std::vector<double> gw_[2];                 // the pooled solve's gains, dim
    std::vector<double> al_[2], be_[2];         // each part's mix into each side: own channel, the other
    std::vector<double> vr_[2 * kBands];        // the path's band vectors, dim
    std::vector<double> a2_;                    // per narrow band, the path's power over both sides

    // each part's way into the mix per band: per side, part and band {LL, RR, Re LR}; between the
    // sides {Re LL, Re RR, Re (LR + RL)} per part and band; the level (LL + RR) and the fast level
    std::vector<double> gam_, x2_, lev_, sf_;
    double fit_[2 * kBands] {}, mixPow_[2 * kBands] {};
    double unexplained_ = 0.0, shift_ = 0.0;
    // per part, at the last solve: its confidence, its split's doubt, the part it shares its sound with
    std::vector<double> conf_, split_;
    std::vector<int> partner_;
    bool confNow_ = false, confWanted_ = true; // this solve reads it; the next must

    // the fast gain's sums: per side and band, the parts' Gram packed (float), against the mix, the
    // mix's power; per band the observations' weight
    bool fastOn_ = false;
    std::vector<float> gz_;
    std::vector<double> vz_;
    double yyf_[2 * kBands] {}, cntf_[kBands] {};
    // their frames waiting to be put in, as the Gram's: per side and band, rows of fbCap_[band]
    // floats from fbBase_[side * kBands + band], the mix's row 0, then each sounding part's as it
    // comes; each frame weighted by its age. Each band's frames are its own, put in when its turn
    // comes (one band a frame, fbTurn_ the next) or when they fill its room (fbMost_ frames), so
    // that no frame puts in every band's at once. Per band: its frames so far, its rows, each
    // part's row (band x parts + part) and each row's part (band x fbRowsMax_ + row)
    std::vector<float> fb_;
    size_t fbBase_[2 * kBands + 1] {};
    int fbCap_[kBands] {}, fbLen_[kBands] {}, fbRows_[kBands] {}, fbFrames_[kBands] {};
    std::vector<int> fbRow_, fbPart_;
    int fbRowsMax_ = 0, fbTurn_ = 0, fbMost_ = 8;

    // the frames waiting to be put in: per narrow band, rows of stride batchCap_[q] floats from
    // batchBase_[q]; the mix's left and right rows 0 and 1, then each part's channels as they come.
    // The narrow bands in groups (q in group q % groups_), each with frames of its own waiting:
    // every frame goes to every group, and one group's are put in a frame, in turn (turn_ the
    // next), so that no frame puts in the whole batch. Per group: its frames waiting, the weight of
    // the next frame's rows (its age), its rows, and each part's left and right row
    // (group x parts + part)
    std::vector<float> batch_;
    std::vector<size_t> batchBase_;
    std::vector<int> batchCap_, batchLen_;
    std::vector<double> batchCnt_;
    int groups_ = 1, turn_ = 0, rowsMax_ = 0;
    std::vector<int> grpFrames_, grpRows_, rowL_, rowR_, rowOfCol_;
    std::vector<float> grpSw_;
    // each packed entry's product among the batch's (rows x rows, the last place a zero: a column
    // with no row) and its imaginary part's sign (Gram::FoldKernel); made for the rows foldCols_
    // and their count foldRows_, again only when a group's differ (most often every group's are
    // the same)
    std::vector<int> foldAt_, foldNeg_, foldCols_;
    int foldRows_ = -1;

    uint64_t frames_ = 0;
    int64_t nextBus_ = 0;
    int solves_ = 0;
    int cleared_ = 0;

    // the solve spread over calls, and the look for buses beside it
    int phase_ = 0, phaseItem_ = 0;
    // the fast gain's (0 none, 1 + side * kBands + band the next piece), with the parts it solves
    // for as its start found them (the whole solve's keep_ then); its own work arrays, as a whole
    // solve's pieces may come between its pieces in another caller
    int fastPhase_ = 0, fastSolves_ = 0;
    std::vector<int> fastIdx_;
    std::vector<char> fastKeep_;
    std::vector<double> fastWork_, fastVec_, fastG0_, fastGp_, fastG_;
    bool looking_ = false, lookDone_ = false;
    int lookItem_ = 0;
    std::vector<int> busCandidates_;
    std::vector<double> busR2_;

    // the master tap and the detector; per frame, each sounding part's sound per sent bin (rows of
    // binCount x 4, contribRow_ per part, -1 none) and through the tap (rows of binCount x 3)
    Tap tap_;
    Detector detector_;
    bool tapOn_ = false, lastTap_ = false;
    int lastHalf_ = 0;
    std::vector<float> contrib_, after_;
    std::vector<int> contribRow_;
    std::vector<double> detPart_, detOwn_;
    // the check's frames, per part the last checkSeconds_ of them in turn: {what is left along the
    // part's sound, the part's power, the reading's variance, the movement's power}
    struct Checked
    {
        std::vector<std::array<double, 4>> frame;
        size_t at = 0;
        bool solved = false;
        double chance = 0.0, apart = 0.0;
    };
    std::vector<Checked> checked_;
    std::vector<float> predAll_;

    // per frame
    std::vector<float> mixS_, dotsF_, dotsRe_, dotsIm_;
    std::vector<float> pred_, corr_;
    std::vector<int> sounding_;
    // per solve
    std::vector<double> pooled_, pooledVec_[2], bandM_;
    std::vector<double> work_, workVec_, workG0_, workGp_, workG_; // a solve's own problem
    std::vector<double> sub_, subVec_, d_, h0_;                   // scaled, inside regularised () and explain ()
    std::vector<int> cols_, idx_, okIdx_, pairOf_, others_, qCols_;
    std::vector<double> qx_;
    int unknowns_ = 0; // a narrow band's solve: its unknowns (okIdx_, pairOf_)
    std::vector<double> blocks_[2 * kBands + 2]; // the look for buses: each side's block per band, then pooled
    std::vector<double> lre_, lim_, cd_, cw_, xs_, hs_, hps_;    // a narrow band's complex solve
    // and per unknown: the pull's share of its answer, alone and with the unknown most like it of
    // another part (likeOf_, -1: none); per column, its unknown (-1: none)
    std::vector<double> like_, pullAlone_, pullWith_;
    std::vector<int> likeOf_, unkOf_;
    std::vector<double> levelAcc_, chanceAcc_, shapeAcc_, usedAcc_, chol_, inv_, invRow_; // the check's, per part
    std::vector<float> leftShape_, leftFree_;
    std::vector<double> gamAcc_, gamPlain_, x2Acc_, wAcc_, levAcc_;
    // the confidence's sums per part: its weight, its confidence, its split's doubt; and the doubt
    // per pair of parts (parts x parts)
    std::vector<double> confW_, confAcc_, splitAcc_, pairAcc_;
    double rfAcc_[2 * kBands] {}, yyAcc_[2 * kBands] {};
    int plainCount_[kBands] {};
    Nnls::Workspace ws_;
    Gram::Kernel kernel_;
    Gram::HermKernel herm_;
    Gram::FoldKernel fold_;
    Gram::CdotKernel cdot_;
    Gram::DdotKernel ddot_;
    Gram::LessKernel less_;
    Gram::LeftKernel left_;
};

} // namespace MixDome
