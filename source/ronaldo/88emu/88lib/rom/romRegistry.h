#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "baseLib/md5.h"
#include "baseLib/sha1.h"
#include "baseLib/sha256.h"

namespace emu88Lib
{
    // ---------------------------------------------------------------------
    // The registry of known ROM images: the SC-55/SC-88 series, the CM and
    // MT-32 LA boards, and the modules built on their engines
    // ---------------------------------------------------------------------
    //
    // Known dumps are content-addressed, so they can be renamed and still resolve
    // to the right slot. The filename table below additionally permits custom
    // ROM builds when they use the board's standardized basename and exact size.
    //
    // Adding support for a newly dumped firmware revision means adding a row
    // here. Nothing else has to change: the scanner derives the candidate sizes
    // to look at, and each board derives the set of images it needs, from this
    // table alone.

    // Includes SC-8820 wave sources used to derive the SC-88Pro set.
    enum class RomDevice : uint8_t
    {
        Sc88,
        Sc88VL,
        Sc88Pro,
        Sc8850,
        Sc55Mk2,
        Sc8820,
        Sc55Mk1,
        Sc55St,
        Cm300,
        Scb55,
        Rlp3237,
        Sc155,
        Sc155Mk2,
        Xpgs,
        Cm32p,
        VeGsPro,
        Scc1a,
        // Has no registry rows of its own: it is a CM-32L and a CM-32P in one case, and the
        // inventory answers every question about it by asking those two.
        Cm64,
        Cm32l,
        // The two MT-32 boards. Roland's service notes call them the old and the new type:
        // the 1.x firmware only runs on the old one and the 2.x firmware only on the new one,
        // and the two need different reverb microcode, so they are separate boards here.
        Mt32Old,
        Mt32New,
        Nu10b,
        Miig5,
        // The CM-32L's later sibling, shared with the CM-500's LA half and the LAPC-N: the same
        // ROMs but its own control ROM, on an 80C198 at two clocks per state.
        Cm32ln,
        // A 16 KiB boot ROM that loads the operating system off the system disk, which is
        // therefore part of the set. Wave ROMs A-C are the CM-32P's three.
        Mv30,
        // The SK-88Pro keyboard: the SC-88Pro engine with its program split over an EPROM
        // (Program) and an undumped parameter mask ROM, whose contents the SC-88Pro control
        // ROM carries at the same addresses (Control). Wave ROMs are the SC-88Pro's.
        Sk88Pro,
        // The SC-880: the SC-88Pro board with its own 2 MiB control ROM.
        Sc880,
        // The PRO-E arranger: an HC11 program ROM and four pattern ROMs (Data 0-3).
        ProE,
        // The JV-1080's successor: its own boot and program ROMs, the JV-1080's four wave ROMs.
        Nu20b,

        Count
    };

    // Shared images name all accepting boards in one registry entry.
    using RomDevices = uint32_t;
    static_assert(static_cast<unsigned>(RomDevice::Count) <= sizeof(RomDevices) * 8);

    constexpr RomDevices romDeviceBit(const RomDevice _device)
    {
        return static_cast<RomDevices>(1u << static_cast<uint8_t>(_device));
    }

    template <typename... Ts> constexpr RomDevices romDevices(const Ts... _devices)
    {
        return (romDeviceBit(_devices) | ...);
    }

    // Which slot of a board's ROM set an image fills.
    enum class RomSlot : uint8_t
    {
        // The single H8 control ROM of an SC-88 class board: code and data in
        // one mask ROM.
        Control,
        // On-chip boot ROM, kept separate from the external program ROM
        // (SC-55mk2 H8/532, SC-8820 and SC-8850 SH7016).
        Internal,
        // External executable flash.
        Program,
        // Non-executable data/tone flash.
        Data,
        // PCM sample data.
        Wave,
        // Microcode for a fixed-function DSP: the CM-32L's Boss reverb gate
        // array steps through it once per sample.
        Reverb,
        // A floppy image the boot ROM loads the operating system from (MV-30): a
        // raw sector dump, read like a ROM and never written.
        Disk,
        // An LCD controller's external character generator ROM.
        Font,

        Count
    };

    // An image the board reads as one piece that was dumped as a pair of chips. The whole
    // is what a board asks for; the two chips are an alternative way to supply it, joined
    // on read, and the whole is cut back up for anything that asks for a single chip. Only
    // the whole index is ever required, so a board is complete with either form.
    //
    // A chip that happens to be a whole image in its own right needs no entry here: it
    // already matches that slot by content.
    struct RomCompositeSlot
    {
        RomDevice device;
        RomSlot slot;
        // The index the board asks for, and the first of the two chip indices that supply
        // it; the second is the one after.
        uint8_t wholeIndex;
        uint8_t firstChip;
        size_t wholeSize;
        size_t chipSize;
        // The MT-32's two firmware EPROMs sit on a 16-bit bus and are byte-multiplexed:
        // even addresses come from the first chip, odd from the second. PCM chips are
        // consecutive address ranges and simply concatenate.
        bool interleaved;
    };

    inline constexpr RomCompositeSlot g_romCompositeSlots[] = {
        {RomDevice::Cm32l, RomSlot::Wave, 0, 1, 0x100000, 0x80000, false},
        {RomDevice::Cm32ln, RomSlot::Wave, 0, 1, 0x100000, 0x80000, false},
        {RomDevice::Mt32Old, RomSlot::Wave, 0, 1, 0x80000, 0x40000, false},
        {RomDevice::Mt32New, RomSlot::Wave, 0, 1, 0x80000, 0x40000, false},
        {RomDevice::Mt32Old, RomSlot::Control, 0, 1, 0x10000, 0x8000, true},
        {RomDevice::Sc88Pro, RomSlot::Wave, 0, 3, 0x800000, 0x400000, false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 1, 5, 0x800000, 0x400000, false},
        {RomDevice::VeGsPro, RomSlot::Wave, 0, 3, 0x800000, 0x400000, false},
        {RomDevice::VeGsPro, RomSlot::Wave, 1, 5, 0x800000, 0x400000, false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 0, 3, 0x800000, 0x400000, false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 1, 5, 0x800000, 0x400000, false},
        {RomDevice::Sc880, RomSlot::Wave, 0, 3, 0x800000, 0x400000, false},
        {RomDevice::Sc880, RomSlot::Wave, 1, 5, 0x800000, 0x400000, false},
    };

    // The composite this index is the whole image of, if any.
    constexpr const RomCompositeSlot* findCompositeWhole(const RomDevice _device, const RomSlot _slot,
                                                         const uint8_t _index)
    {
        for (const auto& composite : g_romCompositeSlots)
        {
            if (composite.device == _device && composite.slot == _slot && composite.wholeIndex == _index)
                return &composite;
        }
        return nullptr;
    }

    // The composite this index is a chip of, if any. Chips are an alternative to their
    // whole image rather than an additional requirement.
    constexpr const RomCompositeSlot* findCompositeChip(const RomDevice _device, const RomSlot _slot,
                                                        const uint8_t _index)
    {
        for (const auto& composite : g_romCompositeSlots)
        {
            if (composite.device == _device && composite.slot == _slot && _index >= composite.firstChip &&
                _index < composite.firstChip + 2)
                return &composite;
        }
        return nullptr;
    }

    constexpr bool isCompositeChip(const RomDevice _device, const RomSlot _slot, const uint8_t _index)
    {
        return findCompositeChip(_device, _slot, _index) != nullptr;
    }

    // An image that also circulates as a read of a larger range, which holds the chip once per
    // copy: the SC-8820's 64 KiB CPU ROM read as 128 KiB. A dump of dumpSize whose copies are
    // all the same is recognized as the image of imageSize that one copy is, by its hash. It
    // is an alternative to that image, never an additional requirement.
    struct RomMirroredSlot
    {
        RomDevice device;
        RomSlot slot;
        uint8_t index;
        size_t imageSize;
        size_t dumpSize;
    };

    inline constexpr RomMirroredSlot g_romMirroredSlots[] = {
        {RomDevice::Sc8820, RomSlot::Internal, 0, 0x10000, 0x20000},
    };

    // Required filenames are intentionally independent of the known hashes
    // below. A correctly sized file with one of these basenames is allowed to
    // boot even when its contents are custom; a known hash is only required for
    // the filename-independent fallback.
    struct RomFileSpec
    {
        RomDevice device;
        RomSlot slot;
        uint8_t index;
        size_t size;
        const char* filename;
        bool normalizeH8Words;
    };

    inline constexpr RomFileSpec g_romFileSpecs[] = {
        {RomDevice::Cm32l, RomSlot::Control, 0, 0x10000, "cm32l_control.bin", false},
        {RomDevice::Cm32l, RomSlot::Wave, 0, 0x100000, "cm32l_wave.bin", false},
        {RomDevice::Cm32l, RomSlot::Wave, 1, 0x80000, "r15449121.bin", false},
        {RomDevice::Cm32l, RomSlot::Wave, 2, 0x80000, "r15179945.bin", false},
        {RomDevice::Cm32l, RomSlot::Reverb, 0, 0x8000, "cm32l_reverb.bin", false},
        // The CM-32LN board takes the CM-32L's wave and reverb images under the same names.
        {RomDevice::Cm32ln, RomSlot::Control, 0, 0x10000, "cm32ln_control.bin", false},
        {RomDevice::Cm32ln, RomSlot::Wave, 0, 0x100000, "cm32l_wave.bin", false},
        {RomDevice::Cm32ln, RomSlot::Wave, 1, 0x80000, "r15449121.bin", false},
        {RomDevice::Cm32ln, RomSlot::Wave, 2, 0x80000, "r15179945.bin", false},
        {RomDevice::Cm32ln, RomSlot::Reverb, 0, 0x8000, "cm32l_reverb.bin", false},
        // The two MT-32 boards are told apart by the size of the control ROM: 64 KiB of 1.x
        // firmware on the old one, 128 KiB of 2.x firmware on the new one. The PCM set is the
        // same on both; the reverb microcode is not, so a custom image goes by the board.
        {RomDevice::Mt32Old, RomSlot::Control, 0, 0x10000, "mt32_control.bin", false},
        {RomDevice::Mt32Old, RomSlot::Wave, 0, 0x80000, "mt32_wave.bin", false},
        {RomDevice::Mt32Old, RomSlot::Wave, 1, 0x40000, "r15179844.bin", false},
        {RomDevice::Mt32Old, RomSlot::Wave, 2, 0x40000, "r15179845.bin", false},
        {RomDevice::Mt32Old, RomSlot::Reverb, 0, 0x8000, "mt32old_reverb.bin", false},
        {RomDevice::Mt32New, RomSlot::Control, 0, 0x20000, "mt32_control.bin", false},
        {RomDevice::Mt32New, RomSlot::Wave, 0, 0x80000, "mt32_wave.bin", false},
        {RomDevice::Mt32New, RomSlot::Wave, 1, 0x40000, "r15179844.bin", false},
        {RomDevice::Mt32New, RomSlot::Wave, 2, 0x40000, "r15179845.bin", false},
        {RomDevice::Mt32New, RomSlot::Reverb, 0, 0x8000, "mt32new_reverb.bin", false},
        {RomDevice::Cm32p, RomSlot::Program, 0, 0x10000, "cm32p_program.bin", false},
        {RomDevice::Cm32p, RomSlot::Wave, 0, 0x80000, "cm32p_wave0.bin", false},
        {RomDevice::Cm32p, RomSlot::Wave, 1, 0x80000, "cm32p_wave1.bin", false},
        {RomDevice::Cm32p, RomSlot::Wave, 2, 0x80000, "cm32p_wave2.bin", false},
        // Wave ROMs A to F, as MAME names them roland_d70_waverom-a.bin to -f.bin; A to C are the
        // CM-32P's three. The system disk is the raw 80 x 2 x 9 x 512 sector image.
        {RomDevice::Mv30, RomSlot::Program, 0, 0x4000, "mv30_boot.bin", false},
        {RomDevice::Mv30, RomSlot::Wave, 0, 0x80000, "mv30_wave_a.bin", false},
        {RomDevice::Mv30, RomSlot::Wave, 1, 0x80000, "mv30_wave_b.bin", false},
        {RomDevice::Mv30, RomSlot::Wave, 2, 0x80000, "mv30_wave_c.bin", false},
        {RomDevice::Mv30, RomSlot::Wave, 3, 0x80000, "mv30_wave_d.bin", false},
        {RomDevice::Mv30, RomSlot::Wave, 4, 0x80000, "mv30_wave_e.bin", false},
        {RomDevice::Mv30, RomSlot::Wave, 5, 0x80000, "mv30_wave_f.bin", false},
        {RomDevice::Mv30, RomSlot::Font, 0, 0x400, "mv30_lcd_font.bin", false},
        {RomDevice::Mv30, RomSlot::Disk, 0, 0xb4000, "mv30_system.img", false},
        {RomDevice::ProE, RomSlot::Program, 0, 0x4000, "proe_ic4.bin", false},
        {RomDevice::ProE, RomSlot::Data, 0, 0x10000, "proe_ic6.bin", false},
        {RomDevice::ProE, RomSlot::Data, 1, 0x10000, "proe_ic7.bin", false},
        {RomDevice::ProE, RomSlot::Data, 2, 0x10000, "proe_ic17.bin", false},
        {RomDevice::ProE, RomSlot::Data, 3, 0x10000, "proe_ic18.bin", false},
        {RomDevice::Sc8820, RomSlot::Internal, 0, 0x10000, "sc8820_internal.bin", false},
        {RomDevice::Sc8820, RomSlot::Program, 0, 0x200000, "sc8820_program.bin", false},
        {RomDevice::Sc8820, RomSlot::Wave, 0, 0x1000000, "sc8820_wave0.bin", false},
        {RomDevice::Sc8820, RomSlot::Wave, 1, 0x800000, "sc8820_wave1.bin", false},
        {RomDevice::Xpgs, RomSlot::Control, 0, 0x80000, "xpgs_control.bin", true},
        {RomDevice::Xpgs, RomSlot::Wave, 0, 0x200000, "xpgs_wave0.bin", false},
        {RomDevice::Xpgs, RomSlot::Wave, 1, 0x200000, "xpgs_wave1.bin", false},
        {RomDevice::Xpgs, RomSlot::Wave, 2, 0x200000, "xpgs_wave2.bin", false},
        {RomDevice::Xpgs, RomSlot::Wave, 3, 0x200000, "xpgs_wave3.bin", false},
        {RomDevice::Xpgs, RomSlot::Wave, 4, 0x200000, "xpgs_wave4.bin", false},
        {RomDevice::Sc88, RomSlot::Control, 0, 0x80000, "sc88_control.bin", true},
        {RomDevice::Sc88VL, RomSlot::Control, 0, 0x80000, "sc88vl_control.bin", true},
        {RomDevice::Sc88Pro, RomSlot::Control, 0, 0x100000, "sc88pro_control.bin", true},
        {RomDevice::Sc88Pro, RomSlot::Wave, 0, 0x800000, "sc88pro_wave0.bin", false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 1, 0x800000, "sc88pro_wave1.bin", false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 2, 0x400000, "sc88pro_wave2.bin", false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 3, 0x400000, "sc88pro_wave_cs0.bin", false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 4, 0x400000, "sc88pro_wave_cs1.bin", false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 5, 0x400000, "sc88pro_wave_cs2.bin", false},
        {RomDevice::Sc88Pro, RomSlot::Wave, 6, 0x400000, "sc88pro_wave_cs3.bin", false},
        {RomDevice::VeGsPro, RomSlot::Control, 0, 0x100000, "vegspro_control.bin", true},
        {RomDevice::VeGsPro, RomSlot::Wave, 0, 0x800000, "vegspro_wave0.bin", false},
        {RomDevice::VeGsPro, RomSlot::Wave, 1, 0x800000, "vegspro_wave1.bin", false},
        {RomDevice::VeGsPro, RomSlot::Wave, 2, 0x400000, "vegspro_wave2.bin", false},
        // The SK-88Pro takes the SC-88Pro's control and wave images under their names.
        {RomDevice::Sk88Pro, RomSlot::Program, 0, 0x80000, "sk88pro_program.bin", true},
        {RomDevice::Sk88Pro, RomSlot::Control, 0, 0x100000, "sc88pro_control.bin", true},
        {RomDevice::Sk88Pro, RomSlot::Wave, 0, 0x800000, "sc88pro_wave0.bin", false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 1, 0x800000, "sc88pro_wave1.bin", false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 2, 0x400000, "sc88pro_wave2.bin", false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 3, 0x400000, "sc88pro_wave_cs0.bin", false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 4, 0x400000, "sc88pro_wave_cs1.bin", false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 5, 0x400000, "sc88pro_wave_cs2.bin", false},
        {RomDevice::Sk88Pro, RomSlot::Wave, 6, 0x400000, "sc88pro_wave_cs3.bin", false},
        // The SC-880 takes the SC-88Pro's wave images under their names.
        {RomDevice::Sc880, RomSlot::Control, 0, 0x200000, "sc880_control.bin", true},
        {RomDevice::Sc880, RomSlot::Wave, 0, 0x800000, "sc88pro_wave0.bin", false},
        {RomDevice::Sc880, RomSlot::Wave, 1, 0x800000, "sc88pro_wave1.bin", false},
        {RomDevice::Sc880, RomSlot::Wave, 2, 0x400000, "sc88pro_wave2.bin", false},
        {RomDevice::Sc880, RomSlot::Wave, 3, 0x400000, "sc88pro_wave_cs0.bin", false},
        {RomDevice::Sc880, RomSlot::Wave, 4, 0x400000, "sc88pro_wave_cs1.bin", false},
        {RomDevice::Sc880, RomSlot::Wave, 5, 0x400000, "sc88pro_wave_cs2.bin", false},
        {RomDevice::Sc880, RomSlot::Wave, 6, 0x400000, "sc88pro_wave_cs3.bin", false},
        {RomDevice::Sc8850, RomSlot::Internal, 0, 0x10000, "sc8850_internal.bin", false},
        {RomDevice::Sc8850, RomSlot::Program, 0, 0x100000, "sc8850_program.bin", false},
        {RomDevice::Sc8850, RomSlot::Data, 0, 0x200000, "sc8850_data.bin", false},
        {RomDevice::Sc8850, RomSlot::Wave, 0, 0x2000000, "sc8850_wave.bin", false},
        {RomDevice::Sc8850, RomSlot::Wave, 0, 0x1000000, "sc8850_wave0.bin", false},
        {RomDevice::Sc8850, RomSlot::Wave, 1, 0x1000000, "sc8850_wave1.bin", false},
        {RomDevice::Sc55Mk2, RomSlot::Internal, 0, 0x8000, "sc55mk2_internal.bin", false},
        {RomDevice::Sc55Mk2, RomSlot::Program, 0, 0x80000, "sc55mk2_program.bin", false},
        {RomDevice::Sc55Mk2, RomSlot::Wave, 0, 0x200000, "sc55mk2_wave0.bin", false},
        {RomDevice::Sc55Mk2, RomSlot::Wave, 1, 0x100000, "sc55mk2_wave1.bin", false},
        {RomDevice::Sc55Mk1, RomSlot::Internal, 0, 0x8000, "sc55mk1_internal.bin", false},
        {RomDevice::Sc55Mk1, RomSlot::Program, 0, 0x40000, "sc55mk1_program.bin", false},
        {RomDevice::Sc55Mk1, RomSlot::Wave, 0, 0x100000, "sc55mk1_wave0.bin", false},
        {RomDevice::Sc55Mk1, RomSlot::Wave, 1, 0x100000, "sc55mk1_wave1.bin", false},
        {RomDevice::Sc55Mk1, RomSlot::Wave, 2, 0x100000, "sc55mk1_wave2.bin", false},
        {RomDevice::Sc55St, RomSlot::Internal, 0, 0x8000, "sc55st_internal.bin", false},
        {RomDevice::Sc55St, RomSlot::Program, 0, 0x40000, "sc55st_program.bin", false},
        {RomDevice::Sc55St, RomSlot::Wave, 0, 0x200000, "sc55st_wave0.bin", false},
        {RomDevice::Sc55St, RomSlot::Wave, 1, 0x100000, "sc55st_wave1.bin", false},
        {RomDevice::Cm300, RomSlot::Internal, 0, 0x8000, "cm300_internal.bin", false},
        {RomDevice::Cm300, RomSlot::Program, 0, 0x40000, "cm300_program.bin", false},
        {RomDevice::Cm300, RomSlot::Wave, 0, 0x100000, "cm300_wave0.bin", false},
        {RomDevice::Cm300, RomSlot::Wave, 1, 0x100000, "cm300_wave1.bin", false},
        {RomDevice::Cm300, RomSlot::Wave, 2, 0x100000, "cm300_wave2.bin", false},
        {RomDevice::Scc1a, RomSlot::Internal, 0, 0x8000, "scc1a_internal.bin", false},
        {RomDevice::Scc1a, RomSlot::Program, 0, 0x40000, "scc1a_program.bin", false},
        {RomDevice::Scc1a, RomSlot::Wave, 0, 0x100000, "scc1a_wave0.bin", false},
        {RomDevice::Scc1a, RomSlot::Wave, 1, 0x100000, "scc1a_wave1.bin", false},
        {RomDevice::Scc1a, RomSlot::Wave, 2, 0x100000, "scc1a_wave2.bin", false},
        {RomDevice::Scb55, RomSlot::Internal, 0, 0x8000, "scb55_internal.bin", false},
        {RomDevice::Scb55, RomSlot::Program, 0, 0x40000, "scb55_program.bin", false},
        {RomDevice::Scb55, RomSlot::Wave, 0, 0x200000, "scb55_wave0.bin", false},
        {RomDevice::Scb55, RomSlot::Wave, 1, 0x100000, "scb55_wave1.bin", false},
        {RomDevice::Rlp3237, RomSlot::Internal, 0, 0x8000, "rlp3237_internal.bin", false},
        {RomDevice::Rlp3237, RomSlot::Program, 0, 0x40000, "rlp3237_program.bin", false},
        {RomDevice::Rlp3237, RomSlot::Wave, 0, 0x200000, "rlp3237_wave0.bin", false},
        {RomDevice::Sc155, RomSlot::Internal, 0, 0x8000, "sc155_internal.bin", false},
        {RomDevice::Sc155, RomSlot::Program, 0, 0x40000, "sc155_program.bin", false},
        {RomDevice::Sc155, RomSlot::Wave, 0, 0x100000, "sc155_wave0.bin", false},
        {RomDevice::Sc155, RomSlot::Wave, 1, 0x100000, "sc155_wave1.bin", false},
        {RomDevice::Sc155, RomSlot::Wave, 2, 0x100000, "sc155_wave2.bin", false},
        {RomDevice::Sc155Mk2, RomSlot::Internal, 0, 0x8000, "sc155mk2_internal.bin", false},
        {RomDevice::Sc155Mk2, RomSlot::Program, 0, 0x80000, "sc155mk2_program.bin", false},
        {RomDevice::Sc155Mk2, RomSlot::Wave, 0, 0x200000, "sc155mk2_wave0.bin", false},
        {RomDevice::Sc155Mk2, RomSlot::Wave, 1, 0x100000, "sc155mk2_wave1.bin", false},
        {RomDevice::Sc88, RomSlot::Wave, 0, 0x200000, "sc88_wave0.bin", false},
        {RomDevice::Sc88, RomSlot::Wave, 1, 0x200000, "sc88_wave1.bin", false},
        {RomDevice::Sc88, RomSlot::Wave, 2, 0x200000, "sc88_wave2.bin", false},
        {RomDevice::Sc88, RomSlot::Wave, 3, 0x200000, "sc88_wave3.bin", false},
        {RomDevice::Sc88VL, RomSlot::Wave, 0, 0x200000, "sc88vl_wave0.bin", false},
        {RomDevice::Sc88VL, RomSlot::Wave, 1, 0x200000, "sc88vl_wave1.bin", false},
        {RomDevice::Sc88VL, RomSlot::Wave, 2, 0x200000, "sc88vl_wave2.bin", false},
        {RomDevice::Sc88VL, RomSlot::Wave, 3, 0x200000, "sc88vl_wave3.bin", false},
        {RomDevice::Nu10b, RomSlot::Internal, 0, 0x10000, "nu10b_internal.bin", false},
        {RomDevice::Nu10b, RomSlot::Program, 0, 0x100000, "nu10b_program.bin", false},
        {RomDevice::Nu10b, RomSlot::Wave, 0, 0x200000, "nu10b_wave0.bin", false},
        {RomDevice::Nu10b, RomSlot::Wave, 1, 0x200000, "nu10b_wave1.bin", false},
        {RomDevice::Nu10b, RomSlot::Wave, 2, 0x200000, "nu10b_wave2.bin", false},
        {RomDevice::Nu10b, RomSlot::Wave, 3, 0x200000, "nu10b_wave3.bin", false},
        {RomDevice::Miig5, RomSlot::Internal, 0, 0x40000, "miig5_internal.bin", false},
        {RomDevice::Miig5, RomSlot::Program, 0, 0x200000, "miig5_program.bin", false},
        {RomDevice::Miig5, RomSlot::Wave, 0, 0x2000000, "miig5_wave.bin", false},
        {RomDevice::Nu20b, RomSlot::Internal, 0, 0x10000, "nu20b_internal.bin", false},
        {RomDevice::Nu20b, RomSlot::Program, 0, 0x200000, "nu20b_program.bin", false},
        {RomDevice::Nu20b, RomSlot::Wave, 0, 0x200000, "nu10b_wave0.bin", false},
        {RomDevice::Nu20b, RomSlot::Wave, 1, 0x200000, "nu10b_wave1.bin", false},
        {RomDevice::Nu20b, RomSlot::Wave, 2, 0x200000, "nu10b_wave2.bin", false},
        {RomDevice::Nu20b, RomSlot::Wave, 3, 0x200000, "nu10b_wave3.bin", false},
    };

    inline constexpr size_t g_romFileSpecCount = sizeof(g_romFileSpecs) / sizeof(g_romFileSpecs[0]);

    struct RomRegistryEntry
    {
        // Which boards accept this image in this slot.
        RomDevices devices;
        RomSlot slot;
        // Chip index within a multi-image slot, or zero for a single image.
        uint8_t index;
        // Exact byte count. Nothing of another size is ever read, so this
        // doubles as the scan's prefilter; the signature in romSignatures.h
        // is the second one.
        size_t size;
        // MD5 of this source layout, after optional CPU word-order normalization.
        baseLib::MD5 hash;
        // How this revision identifies itself. Firmware carries a version
        // string or a pair of version bytes; a mask ROM is identified by its
        // Roland part number or board position instead. Shown in the UI, so it
        // has to be meaningful on its own.
        const char* version;
        // Mask-ROM dumps of 16-bit parts sometimes store the two bytes of each
        // CPU word swapped, and both orientations of the same ROM circulate.
        // Where this is set the scanner also tries the swapped form of a
        // candidate and normalizes a match into CPU order, so either resolves
        // to this entry and getData() is always ready for the H8 core.
        bool wordSwapped;
        bool badDump = false;
        // Linear XP dumps require address/data conversion before board loading.
        bool xpWaveDump = false;
        // Set instead of the MD5 above on a revision catalogued from a published
        // digest rather than from a dump we hold: MAME and munt both print SHA-1, so
        // a firmware nobody here has can still be recognized on a user's machine. The
        // scanner falls back to it exactly when hash is unset, and a row never needs
        // both. Word swapping is not supported alongside it - no such dump circulates
        // in two orientations.
        baseLib::SHA1 sha1 = {};
        // The same for a revision known only by the SHA-256.
        // A row carries exactly one of the three digests.
        baseLib::SHA256 sha256 = {};
        // Images that only run together carry the same non-zero number, unique within
        // their board: the H8/532's on-chip ROM and the program ROM of one SC-55 firmware
        // revision reference each other, so the loader pairs them by this rather than
        // taking the first of each slot it finds.
        uint8_t revision = 0;
    };

    // The SC-88 and SC-88VL run different firmware on the same board, and the
    // difference is not cosmetic: P6DR is the LCD power line on the VL only, so
    // booting one image as the other blanks the display. Content addressing is
    // what keeps them apart.
    inline constexpr RomRegistryEntry g_romRegistry[] = {
        // -----------------------------------------------------------------
        // CM-32L, CM-32LN
        // -----------------------------------------------------------------
        // Two control ROMs run the CM-32L board, in preference order: its own 1.02 and the
        // LAPC-I's 1.00, which is the same firmware on an ISA card and boots identically here.
        // The CM-32LN's, shared with the CM-500 and LAPC-N, is the same board with an 80C198
        // at two clocks per state, so it is a board of its own below. The wave image is
        // R15449121 (the complete MT-32 PCM set) followed by the CM-32L's own extension chip
        // R15179945; the halves are also accepted separately. The reverb microcode R15179917
        // is the new-type MT-32 board's, shared with the MT-100 and RA-50 as well.
        {romDevices(RomDevice::Cm32l), RomSlot::Control, 0, 0x10000, baseLib::MD5("bfff32b6144c1d706109accb6e6b1113"),
         "1.02", false},
        {romDevices(RomDevice::Cm32l), RomSlot::Control, 0, 0x10000, baseLib::MD5("099552dcbc6a94bb0d2abf1281873fa1"),
         "1.00, LAPC-I", false},
        {romDevices(RomDevice::Cm32ln), RomSlot::Control, 0, 0x10000, baseLib::MD5("88f459121acf32923b1d85742c67e9c9"),
         "1.00, CM-32LN/CM-500/LAPC-N", false},
        {romDevices(RomDevice::Cm32l, RomDevice::Cm32ln), RomSlot::Wave, 0, 0x100000,
         baseLib::MD5("08cdcfa0ed93e9cb16afa76e6ac5f0a4"), "R15449121+R15179945", false},
        {romDevices(RomDevice::Cm32l, RomDevice::Cm32ln, RomDevice::Mt32New), RomSlot::Reverb, 0, 0x8000,
         baseLib::MD5("46d3bb96193004181a4db38c0ba92b25"), "R15179917", false},
        // The wave chips as separately dumped halves. They are not required when the combined
        // image above is present; RomInventory::read() joins them when it is not. The first is
        // the complete MT-32 PCM set, which both MT-32 boards take as their whole image below.
        {romDevices(RomDevice::Cm32l, RomDevice::Cm32ln), RomSlot::Wave, 1, 0x80000,
         baseLib::MD5("89e42e386e82e0cacb4a2704a03706ca"), "R15449121", false},
        {romDevices(RomDevice::Cm32l, RomDevice::Cm32ln), RomSlot::Wave, 2, 0x80000,
         baseLib::MD5("f7909bed95b04d8dc4cc47970e2bc3e6"), "R15179945", false},

        // -----------------------------------------------------------------
        // MT-32, old-type board (1.x firmware)
        // -----------------------------------------------------------------
        // An 8095 on a 16-bit bus: the firmware is a pair of 32 KiB EPROMs, so its combined
        // image is the two byte-multiplexed rather than concatenated, and both forms are
        // accepted. Blue Ridge and M-9 are third-party 1.x firmwares, the latter built on
        // 1.07, which it still reports as its version. Control ROMs are listed newest-first.
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 0, 0x10000, baseLib::MD5("5626206284b22c2734f3e9efefcd2675"),
         "1.07, 10 Oct 87", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 0, 0x10000, baseLib::MD5("abe0982e4f662f881affa7d8a932c739"),
         "1.06, 31 Aug 87", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 0, 0x10000, baseLib::MD5("5de47ca37a3712ed32993f865ee9fb5b"),
         "1.05, 06 Aug 87", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 0, 0x10000, baseLib::MD5("c5233e4594f9b7bc4f773ae6ba5aa87d"),
         "1.04, 14 July 87", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 0, 0x10000, baseLib::MD5("9513fec4f09a7d327748340ce3a2a59b"),
         "Blue Ridge, verX.XX 30 Sep 88", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 0, 0x10000, baseLib::MD5("b7180ac1be56e740b0f635062c791b5a"),
         "M-9, ver1.07 10 Oct 87", false},

        // The firmware EPROMs as separately dumped chips: A at IC27 supplies the even
        // addresses, B at IC26 the odd ones. On 1.07 they were also produced as mask ROMs
        // R15449122 and R15449123, but the dumps in circulation are of the socketed parts,
        // so the pair is catalogued by content alone rather than by part number.
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 1, 0x8000, baseLib::MD5("d241220ed9c171ffcf347413eaf5969b"),
         "1.07 A, IC27", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 2, 0x8000, baseLib::MD5("346d6c8ef954c1901822d349dd658aef"),
         "1.07 B, IC26", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 1, 0x8000, baseLib::MD5("2a2e1a6f83d3bfd5799b1b835b68784f"),
         "1.06 A, IC27", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 2, 0x8000, baseLib::MD5("04d9852b98409301ec59f300f6e3d0e9"),
         "1.06 B, IC26", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 1, 0x8000, baseLib::MD5("0dfb58615f6789f9ba382988d88d2014"),
         "1.05 A, IC27", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 2, 0x8000, baseLib::MD5("cd83d3b708887a5822d5155782b922d0"),
         "1.05 B, IC26", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 1, 0x8000, baseLib::MD5("1eddb73995829e4befecd40b13dfb408"),
         "1.04 A, IC27", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 2, 0x8000, baseLib::MD5("87546da1c1b9ad1354baea23a28e6981"),
         "1.04 B, IC26", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 1, 0x8000, baseLib::MD5("c6c8ba9fef6923e1788b8e5e7308df68"),
         "Blue Ridge A", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 2, 0x8000, baseLib::MD5("d5ed9d93730d625df29e910527082a0b"),
         "Blue Ridge B", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 1, 0x8000, baseLib::MD5("4194e653a5ebb2e3217318fc5ea8b9ea"),
         "M-9 A, IC27", false},
        {romDevices(RomDevice::Mt32Old), RomSlot::Control, 2, 0x8000, baseLib::MD5("65cf18bdf8569abe30892be9e12976d0"),
         "M-9 B, IC26", false},

        // The PCM set, which both MT-32 boards share: the single mask ROM R15449121 the later
        // boards carry, which is also the lower half of the CM-32L's image, or the same data
        // as the early old-type board splits it over R15179844 and R15179845.
        {romDevices(RomDevice::Mt32Old, RomDevice::Mt32New), RomSlot::Wave, 0, 0x80000,
         baseLib::MD5("89e42e386e82e0cacb4a2704a03706ca"), "R15449121", false},
        {romDevices(RomDevice::Mt32Old, RomDevice::Mt32New), RomSlot::Wave, 1, 0x40000,
         baseLib::MD5("499539a02b726aa43f9a22cf05c48e7b"), "R15179844", false},
        {romDevices(RomDevice::Mt32Old, RomDevice::Mt32New), RomSlot::Wave, 2, 0x40000,
         baseLib::MD5("0d4908e119ddfa6f0283b46bc9fe744d"), "R15179845", false},
        {romDevices(RomDevice::Mt32Old, RomDevice::Mt32New), RomSlot::Wave, 0, 0x80000,
         baseLib::MD5("21efb00e7881f7fa0b6fcdfadd2d33c3"), "BAD_DUMP: R15449121", false, true},
        // The old board's reverb microcode at IC13. The service notes call it incompatible with
        // the new board's R15179917, and the 16 KiB EPROM 15449109 some units carry instead has
        // not been dumped.
        {romDevices(RomDevice::Mt32Old), RomSlot::Reverb, 0, 0x8000, baseLib::MD5("181499301ad745424fee81ad61102588"),
         "R15179857", false},

        // -----------------------------------------------------------------
        // MT-32, new-type board (2.x firmware)
        // -----------------------------------------------------------------
        // A P8098 on an 8-bit bus, the firmware in a single banked 128 KiB mask ROM whose upper
        // half holds the ROM Play demo songs, and the reverb microcode R15179917 it shares with
        // the CM-32L. 2.03 is the MT-100's firmware; that machine is an MT-32 with a sequencer
        // and a Quick Disk drive on the same main board.
        {romDevices(RomDevice::Mt32New), RomSlot::Control, 0, 0x20000, baseLib::MD5("8c4b2c7708be8e88a3ac14777575629c"),
         "2.07", false},
        {romDevices(RomDevice::Mt32New), RomSlot::Control, 0, 0x20000, baseLib::MD5("daa3ea8e557b85e1ae25a1348db37343"),
         "2.06", false},
        {romDevices(RomDevice::Mt32New), RomSlot::Control, 0, 0x20000, baseLib::MD5("615a866337ecb752768ac03ed4ddf85c"),
         "2.04, 88-11-11", false},
        {romDevices(RomDevice::Mt32New), RomSlot::Control, 0, 0x20000, baseLib::MD5("ef4978c0a278f284d12b1632aa0b804b"),
         "2.03, MT-100", false},

        {romDevices(RomDevice::Cm32p), RomSlot::Program, 0, 0x10000, baseLib::MD5("ccd61a220f433a62a53b48eb9bb36827"),
         "1.00", false},
        // The MV-30 carries these three as its wave ROMs A to C, at the same indices.
        {romDevices(RomDevice::Cm32p, RomDevice::Mv30), RomSlot::Wave, 0, 0x80000,
         baseLib::MD5("21efdc888020fe99303ef34265349021"), "R15179970", false},
        {romDevices(RomDevice::Cm32p, RomDevice::Mv30), RomSlot::Wave, 1, 0x80000,
         baseLib::MD5("69e39536391fe79250f67cd3c7794217"), "R15179971", false},
        {romDevices(RomDevice::Cm32p, RomDevice::Mv30), RomSlot::Wave, 2, 0x80000,
         baseLib::MD5("512bee180e2390b896484adb01f1d215"), "R15179972", false},

        // -----------------------------------------------------------------
        // MV-30
        // -----------------------------------------------------------------
        // The boot ROM, the three wave ROMs it adds to the CM-32P's, the LCD module's T6963C
        // character generator and the system disks. Both disk versions label themselves
        // "MV-30 System Disk Ver.1.0"; the versions are the ones they circulate under.
        {romDevices(RomDevice::Mv30), RomSlot::Program, 0, 0x4000, baseLib::MD5("d49350c3b4e63a890c7719c0ada10fa5"),
         "boot 1.03", false},
        {romDevices(RomDevice::Mv30), RomSlot::Wave, 3, 0x80000, baseLib::MD5("29a74bbbca5a25e6071ff7de3df78341"),
         "D", false},
        {romDevices(RomDevice::Mv30), RomSlot::Wave, 4, 0x80000, baseLib::MD5("53da9e576c406a68d22791f2e59bd3b2"),
         "E", false},
        {romDevices(RomDevice::Mv30), RomSlot::Wave, 5, 0x80000, baseLib::MD5("b308e81824827691a53037fb15fee317"),
         "F", false},
        {romDevices(RomDevice::Mv30), RomSlot::Font, 0, 0x400, baseLib::MD5("732a497464f8f69ccd480dbf61ff0a03"),
         "T6963C CG ROM 0101", false},
        {romDevices(RomDevice::Mv30), RomSlot::Disk, 0, 0xb4000, baseLib::MD5("b6c7e3ae2abdd31720c61f07bc9f71b6"),
         "1.091", false},
        {romDevices(RomDevice::Mv30), RomSlot::Disk, 0, 0xb4000, baseLib::MD5("bea309a1fefa5ca4a43a3bf9417516db"),
         "1.08", false},

        // -----------------------------------------------------------------
        // PRO-E
        // -----------------------------------------------------------------
        // The program ROM says "ver 01.00 041389" on its test screen. The pattern ROMs hold
        // code as well as the styles: the program calls into the banked window.
        {romDevices(RomDevice::ProE), RomSlot::Program, 0, 0x4000, baseLib::MD5("359d35b9238cf7492218a681fd3003e0"),
         "1.00", false},
        {romDevices(RomDevice::ProE), RomSlot::Data, 0, 0x10000, baseLib::MD5("ddf9ba6a5690558107e81f10b2e5dc0d"),
         "IC6", false},
        {romDevices(RomDevice::ProE), RomSlot::Data, 1, 0x10000, baseLib::MD5("5fded9504cfd4142f6bfa8a3c194902a"),
         "IC7", false},
        {romDevices(RomDevice::ProE), RomSlot::Data, 2, 0x10000, baseLib::MD5("c5caa57249fcbc56f65c18a15373a0fa"),
         "IC17", false},
        {romDevices(RomDevice::ProE), RomSlot::Data, 3, 0x10000, baseLib::MD5("035f6449672d4c9e82a890adfe03d1af"),
         "IC18", false},

        // -----------------------------------------------------------------
        // SC-88 / SC-88VL
        // -----------------------------------------------------------------
        // Both state their revision as two bytes following the model name near
        // the end of the image ("SC-88 Ver101" / 01 01, and 01 04 for the VL).
        // The VL dump in circulation is byte-swapped, the SC-88's is not.
        {romDevices(RomDevice::Sc88), RomSlot::Control, 0, 0x80000, baseLib::MD5("0ac771782ea58a53af590ebdf140d517"),
         "1.01", true},
        {romDevices(RomDevice::Sc88VL), RomSlot::Control, 0, 0x80000, baseLib::MD5("25e016e93c8a44ba3c35584462b56d72"),
         "1.04", true},

        // CPU-order hash; the word-swapped image has MD5 c9978604e8036a22a5f7381ae22aa3db.
        {romDevices(RomDevice::Xpgs), RomSlot::Control, 0, 0x80000, baseLib::MD5("2e6d39474b66c7a6a48f7a1a3e5dc403"),
         "G-800 GS-64 3.00 RES-1", true},
        {romDevices(RomDevice::Xpgs), RomSlot::Wave, 4, 0x200000, baseLib::MD5("b2c30824c92c214cb7314d2a58409423"),
         "XP-GS E-10", false},

        // The four internal PCM chips, in bank order.
        {romDevices(RomDevice::Sc88, RomDevice::Sc88VL, RomDevice::Xpgs), RomSlot::Wave, 0, 0x200000,
         baseLib::MD5("6a92b7de3ac7b8205d29ec4497644beb"), "IC325", false},
        {romDevices(RomDevice::Sc88, RomDevice::Sc88VL, RomDevice::Xpgs), RomSlot::Wave, 1, 0x200000,
         baseLib::MD5("d98f4b255d3a7dc830d92c71c25ce2eb"), "IC326", false},
        {romDevices(RomDevice::Sc88, RomDevice::Sc88VL, RomDevice::Xpgs), RomSlot::Wave, 2, 0x200000,
         baseLib::MD5("c05b103d4db110b3962431173cc72967"), "IC327", false},
        {romDevices(RomDevice::Sc88, RomDevice::Sc88VL, RomDevice::Xpgs), RomSlot::Wave, 3, 0x200000,
         baseLib::MD5("bccc26c34cac0d5509e8efb645043b5b"), "IC328", false},

        // -----------------------------------------------------------------
        // SC-88Pro
        // -----------------------------------------------------------------
        // Two control ROMs run on this board and are listed in preference
        // order: the SC-88Pro's own firmware, which states "Ver1.02" in its
        // service screen data, then an SC-GS board dump. That one identifies
        // as "SC-GS" rather than SC-88Pro and carries no version string, so it
        // is named by the revision letter and year in the production-board
        // record that follows the board name. It keeps the SC-88Pro's panel and
        // LCD code and takes MIDI through the sub-MCU.
        //
        // Its three wave ROMs are the VE-GSPro sample set, by part number,
        // shared with the VE-GS Pro below. The 1.02 ROM also stands in for the
        // SK-88Pro's parameter mask ROM, see there.
        {romDevices(RomDevice::Sc88Pro, RomDevice::Sk88Pro), RomSlot::Control, 0, 0x100000,
         baseLib::MD5("9d4c2f123b4451d8ee75c3b982760f28"), "1.02", true},
        {romDevices(RomDevice::Sc88Pro), RomSlot::Control, 0, 0x100000,
         baseLib::MD5("784b3ea762b5f96cabdceb33d121d5e4"), "SC-GS A '96", true},
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 0, 0x800000,
         baseLib::MD5("bd33b20bb5e8f51e436e141f81a75c14"), "R01567167, XP-GS 1.01", false},
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 1, 0x800000,
         baseLib::MD5("125ea2056dc208f04a141b3dcdffdb1b"), "R01567178, SC-GS 1.00", false},
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 2, 0x400000,
         baseLib::MD5("48c3887c9a2a574b907242640fa0a320"), "R01233667, SC-GS 1.00", false},

        // The same PCM as the five 4 MiB mask ROMs the SC-88Pro board carries instead, one
        // per XP chip select. CS4 is R01233667 unchanged, so the row above already is it;
        // these four are the halves of the two larger parts, in chip-select order.
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 3, 0x400000,
         baseLib::MD5("decc8a499b69e68ee8b121d73410c36b"), "CS0, first half of R01567167, derived reference",
         false},
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 4, 0x400000,
         baseLib::MD5("69933f0a2a3f6f4ab53932f40ba63f74"), "CS1, second half of R01567167, derived reference",
         false},
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 5, 0x400000,
         baseLib::MD5("bda725bd1cf8c3911f906314ca162bed"), "CS2, first half of R01567178, derived reference",
         false},
        {romDevices(RomDevice::Sc88Pro, RomDevice::VeGsPro, RomDevice::Sk88Pro, RomDevice::Sc880),
         RomSlot::Wave, 6, 0x400000,
         baseLib::MD5("94e94038993600555b738e8ccc24d8b8"), "CS3, second half of R01567178, derived reference",
         false},

        // -----------------------------------------------------------------
        // VE-GS Pro
        // -----------------------------------------------------------------
        // The headless expansion board: the SC-88Pro engine on the same board
        // map, without the panel sub-MCU. Its program ROM identifies as "SC-GS"
        // revision B '97, has no panel or LCD code and takes MIDI on the H8's
        // SCI. CPU-order hash; the circulating R01780078 dump is word-swapped
        // (MD5 24e1d55fc9e1b03c135994e5ea8589fa).
        {romDevices(RomDevice::VeGsPro), RomSlot::Control, 0, 0x100000,
         baseLib::MD5("f836d9491075c28c1c0587d4876cec65"), "R01780078, SC-GS B '97", true},

        // -----------------------------------------------------------------
        // SK-88Pro
        // -----------------------------------------------------------------
        // The keyboard's program EPROM (MBM27C4096, "Ver1.01" '97): the SC-88Pro's
        // low 128 KiB and its code bank, moved from 0C0000 to 120000, plus the
        // keyboard's own code and tables. The tone and drum parameters at
        // 020000-0BFFFF live in a separate mask ROM that has not been dumped;
        // the SC-88Pro 1.02 control ROM supplies them (every tone and kit plays
        // as on the SC-88Pro). Dumped word-swapped; the hash is CPU order.
        {romDevices(RomDevice::Sk88Pro), RomSlot::Program, 0, 0x80000,
         baseLib::MD5("b55b02cfcd6b971cc8c4ee10bce50019"), "1.01", true},

        // -----------------------------------------------------------------
        // SC-880
        // -----------------------------------------------------------------
        // Ver 1.04 of 1998-02-17 (the test mode's first page; "GS-64 VER=3.00" is its
        // GS version), read off the board's bus with the CPU removed. The
        // rig's A8-A15 header had each adjacent pair of lines crossed; the hash
        // is the image with those put back (the SC-88Pro's tone data at
        // 020000-0FFFFF then lines up byte for byte). CPU order.
        {romDevices(RomDevice::Sc880), RomSlot::Control, 0, 0x200000,
         baseLib::MD5("052707d6a9ec7c4f03d60d1f10464bf0"), "1.04", true},

        // -----------------------------------------------------------------
        // SC-8850
        // -----------------------------------------------------------------
        // The SH7016's on-chip ROM, the CS0 executable flash and the CS3
        // data/tone flash. The wave dump is one image covering both 128-Mbit
        // mask ROMs (IC53 then IC54); the loader splits it.
        {romDevices(RomDevice::Sc8850), RomSlot::Internal, 0, 0x10000, baseLib::MD5("efe1ffb0ccbe1b2ec454692c522494fc"),
         "SH7016 boot", false},
        {romDevices(RomDevice::Sc8850), RomSlot::Program, 0, 0x100000, baseLib::MD5("554d5997dcd9ce6fa0777092ff48f6fa"),
         "XP-GS 1.01 / SC-GS 1.00", false},
        {romDevices(RomDevice::Sc8850), RomSlot::Data, 0, 0x200000, baseLib::MD5("06eee65647b66109efb01eabd6d71248"),
         "tone flash", false},
        {romDevices(RomDevice::Sc8850), RomSlot::Wave, 0, 0x2000000, baseLib::MD5("e8eb6ac0e394997dfbc17064f9f4a70e"),
         "IC53+IC54, unscrambled", false},

        {romDevices(RomDevice::Sc8850), RomSlot::Wave, 1, 0x1000000, baseLib::MD5("d5016082b2d0f12c235bacb9469acb07"),
         "IC54, decoded", false},
        {romDevices(RomDevice::Sc8850, RomDevice::Sc8820), RomSlot::Wave, 0, 0x1000000,
         baseLib::MD5("aeac599d472090323bf17a1905cfb166"), "R01891445, XP dump layout", false, false, true},
        // Reference hash derived by encoding the verified IC54 decoded image.
        {romDevices(RomDevice::Sc8850), RomSlot::Wave, 1, 0x1000000, baseLib::MD5("960e4c3d9195968a22567d36c763988f"),
         "R01891456, XP dump layout (derived reference)", false, false, true},

        // -----------------------------------------------------------------
        // SC-8820
        // -----------------------------------------------------------------
        // The first 20 MiB supplies the exact SC-88Pro waves. SC-8850 still
        // requires its native wave image above; the extensions differ.
        // R02015367 is the SH7016's on-chip ROM. The reconstruction made before
        // it was dumped still boots; listed second, the dump wins when both are
        // present.
        {romDevices(RomDevice::Sc8820), RomSlot::Internal, 0, 0x10000, baseLib::MD5("d1be6db8885cb9e56fe52cd587e9d639"),
         "SH7016 boot", false},
        {romDevices(RomDevice::Sc8820), RomSlot::Internal, 0, 0x10000, baseLib::MD5("b03dc0c554fae77bb1782da4ccfadfbd"),
         "BAD_DUMP: reconstructed CPU ROM", false, true},
        {romDevices(RomDevice::Sc8820), RomSlot::Program, 0, 0x200000, baseLib::MD5("79f7d20691ef98b4408592e0e70132d5"),
         "program and tone flash, 2000-11-28", false},
        {romDevices(RomDevice::Sc8820, RomDevice::Sc8850), RomSlot::Wave, 0, 0x1000000,
         baseLib::MD5("2ce0dfb99b0fbe4313b225d37d68ac95"), "CS0", false},
        {romDevices(RomDevice::Sc8820), RomSlot::Wave, 1, 0x800000, baseLib::MD5("35551cfb0cb36b95de6301a617249178"),
         "CS1", false},

        // -----------------------------------------------------------------
        // SC-55mk2
        // -----------------------------------------------------------------
        // The H8/532's on-chip boot ROM, the program ROM and the two raw PCM
        // mask-ROM dumps the board de-scrambles itself.
        {romDevices(RomDevice::Sc55Mk2, RomDevice::Sc55St, RomDevice::Sc155Mk2), RomSlot::Internal, 0, 0x8000,
         baseLib::MD5("4ca058f7db05f51e97bb30a162e9610a"), "H8/532 boot", false},
        {romDevices(RomDevice::Sc55Mk2, RomDevice::Sc155Mk2), RomSlot::Program, 0, 0x80000,
         baseLib::MD5("63b24c7193ce34afefce9cec32ac39f0"), "1.01, R00233567", false},
        // The SC-55st program ROM is 256 KiB, half the size of the SC-55mk2.
        {romDevices(RomDevice::Sc55St), RomSlot::Program, 0, 0x40000, baseLib::MD5("fe2ba2027fa06dca43f2379f18b24a4d"),
         "1.00, R00561423", false},
        // The six images shingo45endo's sc55mk2-ctf-patcher makes of it, which give the mkII
        // back the SC-55's "alternate voicings": a variation the module has no tone for falls
        // back to the capital tone instead of staying silent. The tone mode picks which
        // fallbacks apply (the SC-55's, strictly the SC-55's, or the mkII's own sub-capitals)
        // and the drum mode whether drum sets 1-64 (SC-55 v1.21) or 1-48 (v2.00) get them.
        {romDevices(RomDevice::Sc55Mk2), RomSlot::Program, 0, 0x80000, baseLib::MD5("34e5802afd4c12230e775e0c94c4873b"),
         "GS-28 2.00, CTF patch: SC-55 tones, SC-55 v1.21 drums", false},
        {romDevices(RomDevice::Sc55Mk2), RomSlot::Program, 0, 0x80000, baseLib::MD5("c3db7620a8438c48e96f4b343da48943"),
         "GS-28 2.00, CTF patch: SC-55 tones, SC-55 v2.00 drums", false},
        {romDevices(RomDevice::Sc55Mk2), RomSlot::Program, 0, 0x80000, baseLib::MD5("08fc3433479b1d60c7070ecec25ac532"),
         "GS-28 2.00, CTF patch: strict SC-55 tones, SC-55 v1.21 drums", false},
        {romDevices(RomDevice::Sc55Mk2), RomSlot::Program, 0, 0x80000, baseLib::MD5("40c1447c07aca6f299c7722d09791c56"),
         "GS-28 2.00, CTF patch: strict SC-55 tones, SC-55 v2.00 drums", false},
        {romDevices(RomDevice::Sc55Mk2), RomSlot::Program, 0, 0x80000, baseLib::MD5("1bfee46852377ada090dd2b2e76fd6ed"),
         "GS-28 2.00, CTF patch: SC-55mkII tones, SC-55 v1.21 drums", false},
        {romDevices(RomDevice::Sc55Mk2), RomSlot::Program, 0, 0x80000, baseLib::MD5("f365d0131fe381c82f99117ca08cc953"),
         "GS-28 2.00, CTF patch: SC-55mkII tones, SC-55 v2.00 drums", false},
        {romDevices(RomDevice::Sc55Mk2, RomDevice::Sc55St, RomDevice::Scb55, RomDevice::Sc155Mk2), RomSlot::Wave, 0,
         0x200000, baseLib::MD5("30df645acf7f1b621d5f2891ea53e00b"), "PCM 1", false},
        {romDevices(RomDevice::Sc55Mk2, RomDevice::Sc55St, RomDevice::Scb55, RomDevice::Sc155Mk2), RomSlot::Wave, 1,
         0x100000, baseLib::MD5("f86e0433a11707a048a8a79e8d98a3be"), "PCM 2", false},

        // -----------------------------------------------------------------
        // SC-55 (first generation)
        // -----------------------------------------------------------------
        // Unlike the mkII, the original board has a 256 KiB program ROM and
        // three separate 1 MiB PCM mask ROMs. Five firmware revisions circulate, and
        // each one's H8/532 on-chip ROM belongs with its program ROM: the loader pairs
        // them by the revision number. 1.21 is the one hashed here and the preferred
        // one; 1.20 shares its on-chip ROM, and 2.00 runs on the SC-155's.
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Internal, 0, 0x8000, baseLib::MD5("462cb3a2ce9e54f4e54a52f643931ffd"),
         "1.20/1.21, R15199778", false, false, false, {}, {}, 1},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Program, 0, 0x40000, baseLib::MD5("6b61186953b50d900e430ae6a996bda7"),
         "1.21, R15209363", false, false, false, {}, {}, 1},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Program, 0, 0x40000, baseLib::MD5("181b86f1c5a81caa65b6cebbf7c2678b"),
         "1.20, R15209337", false, false, false, {}, {}, 1},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Internal, 0, 0x8000, baseLib::MD5("6b74988a79c2a48239809f07a54175b3"),
         "2.00, R15199799", false, false, false, {}, {}, 2},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Program, 0, 0x40000, baseLib::MD5("d79cf9c9aa88416372cb0fd318f79beb"),
         "2.00, R15209387", false, false, false, {}, {}, 2},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Internal, 0, 0x8000, baseLib::MD5("b301bfdaac9650ac97322f533396fdfb"),
         "1.10, R15199736", false, false, false, {}, {}, 3},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Program, 0, 0x40000, baseLib::MD5("c0f0c8c2ffcfaf9a56c7e0d2dd440857"),
         "1.10, R15209275", false, false, false, {}, {}, 3},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Internal, 0, 0x8000, baseLib::MD5("c4e923344906aa630ab1b950720db386"),
         "1.00, R15199748", false, false, false, {}, {}, 4},
        {romDevices(RomDevice::Sc55Mk1), RomSlot::Program, 0, 0x40000, baseLib::MD5("7e90b34c777e2c5e1277ae559d959c26"),
         "1.00, R15449258", false, false, false, {}, {}, 4},
        {romDevices(RomDevice::Sc55Mk1, RomDevice::Sc155), RomSlot::Wave, 0, 0x100000,
         baseLib::MD5("5f40d5297f47358ddea43b8d225874cc"), "R15209276", false},
        {romDevices(RomDevice::Sc55Mk1, RomDevice::Sc155), RomSlot::Wave, 1, 0x100000,
         baseLib::MD5("f78fb079a7d8c5f1eb04e0fd5aedbc9e"), "R15209277", false},
        {romDevices(RomDevice::Sc55Mk1, RomDevice::Sc155), RomSlot::Wave, 2, 0x100000,
         baseLib::MD5("53c013d4bad0337385cfda2631e5b78e"), "R15209281", false},

        // Additional SC-55-family dumps present in the reference checkout.
        // CM-300/SCC-1 PCM dumps match MAME's SHA-1 references for these chips;
        // the SCC-1A carries the same three.
        {romDevices(RomDevice::Cm300, RomDevice::Scc1a), RomSlot::Wave, 0, 0x100000,
         baseLib::MD5("1e8c539412480c3c261d82e049a8bb10"), "R15279806", false},
        {romDevices(RomDevice::Cm300, RomDevice::Scc1a), RomSlot::Wave, 1, 0x100000,
         baseLib::MD5("fb28743cef3fa73542554f68a8e2297f"), "R15279807", false},
        {romDevices(RomDevice::Cm300, RomDevice::Scc1a), RomSlot::Wave, 2, 0x100000,
         baseLib::MD5("f86e0433a11707a048a8a79e8d98a3be"), "R15279808", false},
        // CM-300/SCC-1 firmware 1.20 and 1.10 (they state "GS Standard VER=1.xx").
        // Both run on MCU ROM R15199774, which has not been dumped here and is catalogued
        // from the SHA-256.
        {romDevices(RomDevice::Cm300), RomSlot::Internal, 0, 0x8000, {}, "R15199774", false, false, false, {},
         baseLib::SHA256("72ed35481efbf25b3c492b83183655d17a3b266ecb30ffbc6dc977e6a8d261b2")},
        {romDevices(RomDevice::Cm300), RomSlot::Program, 0, 0x40000, baseLib::MD5("437d9575678bdcc30c2f0e1a32765027"),
         "1.20, R15279812", false},
        {romDevices(RomDevice::Cm300), RomSlot::Program, 0, 0x40000, baseLib::MD5("b2c215cdf5325ec84ecde86a5d3d1eb8"),
         "1.10, R15279809", false},
        // The SCC-1A, the card's later revision: its own MCU ROM and firmware 1.30.
        {romDevices(RomDevice::Scc1a), RomSlot::Internal, 0, 0x8000, baseLib::MD5("c40042f1469eec55870391f131c96230"),
         "R00128523", false},
        {romDevices(RomDevice::Scc1a), RomSlot::Program, 0, 0x40000, baseLib::MD5("cfbd838e3fe6bcfb92f2587fafee048e"),
         "1.30, R00128567", false},
        {romDevices(RomDevice::Scb55, RomDevice::Rlp3237), RomSlot::Internal, 0, 0x8000,
         baseLib::MD5("31883de733ad34858bfd262b8fcf2fb6"), "R15199827", false},
        {romDevices(RomDevice::Scb55), RomSlot::Program, 0, 0x40000, baseLib::MD5("89d8263a413326249c042da8bcd0fda1"),
         "R15279828", false},
        // The RLP-3237's own program 2.01 hasn't been dumped here, so it is catalogued
        // from the SHA-256 digest.
        {romDevices(RomDevice::Rlp3237), RomSlot::Program, 0, 0x40000, {}, "2.01, R15209486", false, false, false, {},
         baseLib::SHA256("e0a3d6d9b05e82374a0d289901273ce560ce1ead86459c75f844158b32d204a9")},
        {romDevices(RomDevice::Rlp3237), RomSlot::Wave, 0, 0x200000, baseLib::MD5("16c605f5c3e7c6870706b8b23dcca269"),
         "R15279824", false},
        {romDevices(RomDevice::Sc155), RomSlot::Internal, 0, 0x8000, baseLib::MD5("6b74988a79c2a48239809f07a54175b3"),
         "R15199799", false},
        {romDevices(RomDevice::Sc155), RomSlot::Program, 0, 0x40000, baseLib::MD5("5c7c6ab34ef6da079b05a36fd23c9c91"),
         "SC-155 control", false},

        // -----------------------------------------------------------------
        // JV-1080
        // -----------------------------------------------------------------
        // The SH7034's on-chip boot ROM, the program ROM and the four PCM mask ROMs as raw
        // dumps, which de-scramble like the SC-88's. The JV-2080 has the same four PCM ROMs.
        {romDevices(RomDevice::Nu10b), RomSlot::Internal, 0, 0x10000, baseLib::MD5("e81ac462597571c9cde1739e92c08da2"),
         "R00677323", false},
        {romDevices(RomDevice::Nu10b), RomSlot::Program, 0, 0x100000, baseLib::MD5("6a950fe278c88d33b3b60f936abcedca"),
         "R00678167", false},
        {romDevices(RomDevice::Nu10b, RomDevice::Nu20b), RomSlot::Wave, 0, 0x200000,
         baseLib::MD5("3a2b61cf66ed3edc447a762accd5fc40"), "PCM 1", false},
        {romDevices(RomDevice::Nu10b, RomDevice::Nu20b), RomSlot::Wave, 1, 0x200000,
         baseLib::MD5("ab91066ef997237039655ad676195746"), "PCM 2", false},
        {romDevices(RomDevice::Nu10b, RomDevice::Nu20b), RomSlot::Wave, 2, 0x200000,
         baseLib::MD5("d42c1efacde5cff241e9e5be0d183d4e"), "PCM 3", false},
        {romDevices(RomDevice::Nu10b, RomDevice::Nu20b), RomSlot::Wave, 3, 0x200000,
         baseLib::MD5("f6448c563ce0df27d18bb59abc58ab72"), "PCM 4", false},

        // -----------------------------------------------------------------
        // XV-3080
        // -----------------------------------------------------------------
        // The SH7042A's mask ROM, the program ROM and the wave image both XPs read, already
        // decoded - its header text is legible - and stamped "Ver001" and 1999-10-13.
        {romDevices(RomDevice::Miig5), RomSlot::Internal, 0, 0x40000, baseLib::MD5("d44e423549b50f2f7d5cd6b71067e3b0"),
         "SH7042A mask ROM", false},
        {romDevices(RomDevice::Miig5), RomSlot::Program, 0, 0x200000, baseLib::MD5("34cd67b9ba09a1f4ad078f1595e76b50"),
         "1.11", false},
        {romDevices(RomDevice::Miig5), RomSlot::Wave, 0, 0x2000000, baseLib::MD5("54731f82ec7fba29baf8ad1ee043fb17"),
         "Ver001 1999-10-13, decoded", false},

        // -----------------------------------------------------------------
        // JV-2080
        // -----------------------------------------------------------------
        // Its own SH7034 boot ROM and the 2 MiB program ROM; the wave ROMs are the JV-1080's, above.
        {romDevices(RomDevice::Nu20b), RomSlot::Internal, 0, 0x10000, baseLib::MD5("f7dea174bb8cf0ff7e996d810e7d4644"),
         "SH7034 mask ROM", false},
        {romDevices(RomDevice::Nu20b), RomSlot::Program, 0, 0x200000, baseLib::MD5("94272c536cec2e2d71f53cc05305030c"),
         "1.02", false},

        // -----------------------------------------------------------------
    };

    inline constexpr size_t g_romRegistrySize = sizeof(g_romRegistry) / sizeof(g_romRegistry[0]);

    constexpr bool usedBy(const RomRegistryEntry& _entry, const RomDevice _device)
    {
        return (_entry.devices & romDeviceBit(_device)) != 0;
    }

    // Human-readable slot name, for the "these images are missing" notice.
    constexpr const char* toString(const RomSlot _slot)
    {
        switch (_slot)
        {
        case RomSlot::Control:
            return "Control ROM";
        case RomSlot::Internal:
            return "Internal ROM";
        case RomSlot::Program:
            return "Program ROM";
        case RomSlot::Data:
            return "Data ROM";
        case RomSlot::Wave:
            return "Wave ROM";
        case RomSlot::Reverb:
            return "Reverb ROM";
        case RomSlot::Disk:
            return "System Disk";
        case RomSlot::Font:
            return "Character ROM";
        default:
            return "ROM";
        }
    }

    // Board name. Kept here rather than taken from DeviceProfile: every board of the
    // registry is a DeviceModel today, but the two are not the same list by design.
    constexpr const char* toString(const RomDevice _device)
    {
        switch (_device)
        {
        case RomDevice::Sc88:
            return "SC-88";
        case RomDevice::Sc88VL:
            return "SC-88VL";
        case RomDevice::Sc88Pro:
            return "SC-88Pro";
        case RomDevice::VeGsPro:
            return "VE-GS Pro";
        case RomDevice::Sc8850:
            return "SC-8850";
        case RomDevice::Sc55Mk2:
            return "SC-55mkII";
        case RomDevice::Xpgs:
            return "XPGS / G-800";
        case RomDevice::Sc8820:
            return "SC-8820";
        case RomDevice::Sc55Mk1:
            return "SC-55";
        case RomDevice::Sc55St:
            return "SC-55st";
        case RomDevice::Cm300:
            return "CM-300 / SCC-1";
        case RomDevice::Scc1a:
            return "SCC-1A";
        case RomDevice::Cm32p:
            return "CM-32P";
        case RomDevice::Cm32l:
            return "CM-32L";
        case RomDevice::Mt32Old:
            return "MT-32 (old board, 1.x)";
        case RomDevice::Mt32New:
            return "MT-32 (new board, 2.x)";
        case RomDevice::Cm32ln:
            return "CM-32LN";
        case RomDevice::Cm64:
            return "CM-64";
        case RomDevice::Scb55:
            return "SCB-55";
        case RomDevice::Rlp3237:
            return "RLP-3237";
        case RomDevice::Sc155:
            return "SC-155";
        case RomDevice::Sc155Mk2:
            return "SC-155mkII";
        case RomDevice::Nu10b:
            return "JV-1080";
        case RomDevice::Miig5:
            return "XV-3080";
        case RomDevice::Nu20b:
            return "JV-2080";
        case RomDevice::Mv30:
            return "MV-30";
        case RomDevice::Sk88Pro:
            return "SK-88Pro";
        case RomDevice::Sc880:
            return "SC-880";
        case RomDevice::ProE:
            return "PRO-E";
        default:
            return "unknown";
        }
    }

    // The first board an entry belongs to. Shared images name several; the
    // first is the one they are described by.
    constexpr RomDevice primaryDevice(const RomRegistryEntry& _entry)
    {
        for (uint8_t i = 0; i < static_cast<uint8_t>(RomDevice::Count); ++i)
        {
            if (_entry.devices & static_cast<RomDevices>(1u << i))
                return static_cast<RomDevice>(i);
        }
        return RomDevice::Sc88;
    }

    // Identifies a row the way it is shown to the user, e.g. "SC-88VL 1.04" or
    // "SC-88 Wave ROM 2 (IC327)".
    inline std::string describe(const RomRegistryEntry& _entry)
    {
        std::string result = toString(primaryDevice(_entry));

        if (_entry.slot != RomSlot::Control)
        {
            result += ' ';
            result += toString(_entry.slot);
            // Number slots that require multiple images on an accepting board.
            for (const auto& other : g_romRegistry)
            {
                if (&other != &_entry && (other.devices & _entry.devices) != 0 && other.slot == _entry.slot &&
                    other.index != _entry.index)
                {
                    result += ' ' + std::to_string(_entry.index);
                    break;
                }
            }
        }

        if (_entry.version && *_entry.version)
            result += _entry.slot == RomSlot::Control ? std::string(" ") + _entry.version
                                                      : std::string(" (") + _entry.version + ')';
        return result;
    }

    // Looks a candidate up by content. _wordSwappedOnly restricts the search to
    // rows whose dump is known to circulate byte-swapped, so a normalization is
    // never invented for a ROM that does not need one. Rows catalogued by a published
    // SHA-1 or SHA-256 are never returned: they carry no MD5 to compare against.
    inline const RomRegistryEntry* findRegistryEntry(const size_t _size, const baseLib::MD5& _hash,
                                                     const bool _wordSwappedOnly = false)
    {
        for (const auto& entry : g_romRegistry)
        {
            if (entry.size != _size || (_wordSwappedOnly && !entry.wordSwapped) || !entry.hash.isValid())
                continue;
            if (entry.hash == _hash)
                return &entry;
        }
        return nullptr;
    }
} // namespace emu88Lib
