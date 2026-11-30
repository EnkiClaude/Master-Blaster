#pragma once
// Match EQ: ten broad bells at octave centres (31.5 Hz ... 16 kHz) whose gains
// are fitted so the mix's long-term spectrum moves towards a reference
// track's. The fit is a regularised least-squares solve, because neighbouring
// bells overlap: setting each bell to the difference at its own centre would
// overshoot wherever two bells add up.
#include "Filters.h"
#include <array>
#include <vector>

namespace mb
{
struct MatchEq
{
    static constexpr int kBands = 10;
    static constexpr double kQ = 1.0;           // about 1.4 octaves wide: broad, musical moves
    static constexpr double kMaxGainDb = 6.0;   // keep corrections gentle

    static constexpr std::array<double, kBands> centres { 31.5, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 };

    // Fits band gains (dB) so that sum_i g_i * shape_i(f) approximates diffDb(f).
    // freqs / diffDb: the curve to match, on any frequency grid. Points outside
    // 25 Hz - 18 kHz are ignored (sub-bass rumble and the top octave are mostly
    // noise in a long-term average).
    static std::array<double, kBands> fit (const std::vector<double>& freqs, const std::vector<double>& diffDb, double sampleRate = 48000.0)
    {
        constexpr int n = kBands;
        // shape_i(f): each bell's response in dB per dB of gain, measured at +1 dB
        std::vector<std::array<double, n>> shape;
        std::vector<double> target;
        for (size_t k = 0; k < freqs.size(); ++k)
        {
            const double f = freqs[k];
            if (f < 25.0 || f > 18000.0 || f >= sampleRate * 0.49) continue;
            std::array<double, n> row {};
            for (int i = 0; i < n; ++i)
            {
                MatchedBiquad b;
                b.setup (MatchedBiquad::Type::bell, centres[(size_t) i], kQ, 1.0, sampleRate);
                row[(size_t) i] = b.magnitudeDb (f, sampleRate);
            }
            shape.push_back (row);
            target.push_back (diffDb[k]);
        }
        std::array<double, n> g {};
        if (shape.size() < (size_t) n) return g;

        // Normal equations (A^T A + lambda I) g = A^T d. A small ridge term keeps
        // bands with little supporting data near 0 dB instead of letting them run off.
        double ata[n][n] = {}, atd[n] = {};
        for (size_t k = 0; k < shape.size(); ++k)
            for (int i = 0; i < n; ++i)
            {
                atd[i] += shape[k][(size_t) i] * target[k];
                for (int j = 0; j < n; ++j) ata[i][j] += shape[k][(size_t) i] * shape[k][(size_t) j];
            }
        const double lambda = 0.02 * (double) shape.size() / n;
        for (int i = 0; i < n; ++i) ata[i][i] += lambda;

        // Gaussian elimination with partial pivoting (10x10).
        double m[n][n + 1];
        for (int i = 0; i < n; ++i) { for (int j = 0; j < n; ++j) m[i][j] = ata[i][j]; m[i][n] = atd[i]; }
        for (int c = 0; c < n; ++c)
        {
            int piv = c;
            for (int r = c + 1; r < n; ++r) if (std::abs (m[r][c]) > std::abs (m[piv][c])) piv = r;
            for (int j = 0; j <= n; ++j) std::swap (m[c][j], m[piv][j]);
            if (std::abs (m[c][c]) < 1e-12) continue;
            for (int r = 0; r < n; ++r)
            {
                if (r == c) continue;
                const double f = m[r][c] / m[c][c];
                for (int j = c; j <= n; ++j) m[r][j] -= f * m[c][j];
            }
        }
        for (int i = 0; i < n; ++i)
            g[(size_t) i] = std::abs (m[i][i]) > 1e-12 ? std::clamp (m[i][n] / m[i][i], -kMaxGainDb, kMaxGainDb) : 0.0;
        return g;
    }

    // Response of the whole match curve in dB at f (for the UI and tests).
    static double responseDb (const std::array<double, kBands>& gainsDb, double f, double sampleRate)
    {
        double db = 0.0;
        for (int i = 0; i < kBands; ++i)
        {
            if (std::abs (gainsDb[(size_t) i]) < 1e-6) continue;
            MatchedBiquad b;
            b.setup (MatchedBiquad::Type::bell, centres[(size_t) i], kQ, gainsDb[(size_t) i], sampleRate);
            db += b.magnitudeDb (f, sampleRate);
        }
        return db;
    }
};
} // namespace mb
