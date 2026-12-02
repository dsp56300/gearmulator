-- How the editor shows each algorithm: its tabs, in order, and each tab's page.
--
--   tab      section    the firmware section it shows, or a tab of its own from 256
--            switch     { parameter, bit }: the section's effect on/off switch, on the tab
--            hidden     the tab goes while this data expression holds: the unit skips all of it
--            density    which of the three control sizes the page fits at without scrolling
--            bands      the page stacks bands, a band puts columns side by side, a column stacks
--                       panels; widths are dp, slots is how many controls fill a line of the
--                       column's groups
--   panel    kind       "controls": single controls, its cells in order
--                       "grid": a table of the parameters that repeat per voice, tap or band, its
--                       rows split into blocks side by side
--                       "bank": one row of vertical sliders, a cell per column
--                       "mixer": a channel strip per row, knobs and a fader for its Level column
--            hidden     as for a tab; a grid's rows have one too
--   cell     a parameter's name, { name, skip = <expression> } for one the unit skips while the
--            expression holds, false for an empty table cell
--
-- The bands are arranged for a page 1444 dp wide and 463 dp high (48 dp less per further row of
-- tabs), with the sizes of ol3sPages.lua.

ol3sLayout = {
	[0] = {	-- Hall
		{ section = 3, title = "Reverb", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Hall_03_RevTime", "Hall_03_PreDelay", "Hall_03_ERDelay", "Hall_03_ERMixLevel", "Hall_03_Diffusion" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "Hall_03_HFDamp", "Hall_03_Bass", "Hall_03_Treble" } },
					{ kind = "controls", title = "Output", cells = { "Hall_03_DirectLevel", "Hall_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Hall_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Hall_0C_LoMidF", "Hall_0C_LoMidQ", "Hall_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Hall_0C_HiMidF", "Hall_0C_HiMidQ", "Hall_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Hall_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Hall_0C_Level" } },
				} },
			} },
		} },
	},
	[1] = {	-- Room 1
		{ section = 3, title = "Reverb", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Rm1_03_RevTime", "Rm1_03_PreDelay", "Rm1_03_ERDelay", "Rm1_03_ERMixLevel", "Rm1_03_Diffusion" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "Rm1_03_HFDamp", "Rm1_03_Bass", "Rm1_03_Treble" } },
					{ kind = "controls", title = "Output", cells = { "Rm1_03_DirectLevel", "Rm1_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Rm1_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Rm1_0C_LoMidF", "Rm1_0C_LoMidQ", "Rm1_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Rm1_0C_HiMidF", "Rm1_0C_HiMidQ", "Rm1_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Rm1_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Rm1_0C_Level" } },
				} },
			} },
		} },
	},
	[2] = {	-- Room 2
		{ section = 3, title = "Reverb", density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 5, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Rm2_03_RevTime", "Rm2_03_PreDelay", "Rm2_03_Diffusion", "Rm2_03_Density", "Rm2_03_Attack" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 855, slots = 3, panels = {
					{ kind = "controls", title = "Tone", cells = { "Rm2_03_HFDamp", "Rm2_03_Bass", "Rm2_03_Treble" } },
				} },
				{ width = 575, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "Rm2_03_DirectLevel", "Rm2_03_EffectLevel" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Early Reflections", columns = { "Delay L", "Delay R", "Level L", "Level R" }, rows = {
						{ title = "ER 1", cells = { "Rm2_03_ERDlyL1", "Rm2_03_ERDlyR1", "Rm2_03_ERMixLevL1", "Rm2_03_ERMixLevR1" } },
						{ title = "ER 2", cells = { "Rm2_03_ERDlyL2", "Rm2_03_ERDlyR2", "Rm2_03_ERMixLevL2", "Rm2_03_ERMixLevR2" } },
						{ title = "ER 3", cells = { "Rm2_03_ERDlyL3", "Rm2_03_ERDlyR3", "Rm2_03_ERMixLevL3", "Rm2_03_ERMixLevR3" } },
					} },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Rm2_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Rm2_0C_LoMidF", "Rm2_0C_LoMidQ", "Rm2_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Rm2_0C_HiMidF", "Rm2_0C_HiMidQ", "Rm2_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Rm2_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Rm2_0C_Level" } },
				} },
			} },
		} },
	},
	[3] = {	-- Plate
		{ section = 3, title = "Reverb", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 472, slots = 1, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Plt_03_RevTime", "Plt_03_PreDelay", "Plt_03_Diffusion" } },
				} },
				{ width = 472, slots = 1, panels = {
					{ kind = "controls", title = "Tone", cells = { "Plt_03_HFDamp", "Plt_03_Bass", "Plt_03_Treble" } },
				} },
				{ width = 472, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Plt_03_DirectLevel", "Plt_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Plt_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Plt_0C_LoMidF", "Plt_0C_LoMidQ", "Plt_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Plt_0C_HiMidF", "Plt_0C_HiMidQ", "Plt_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Plt_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Plt_0C_Level" } },
				} },
			} },
		} },
	},
	[4] = {	-- Stereo Reverb
		{ section = 3, title = "Reverb", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "StRv_03_RevTime", "StRv_03_PreDelay", "StRv_03_HPFilter", "StRv_03_LPFilter", "StRv_03_DirectLevel", "StRv_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "StRv_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "StRv_0C_LoMidF", "StRv_0C_LoMidQ", "StRv_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "StRv_0C_HiMidF", "StRv_0C_HiMidQ", "StRv_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "StRv_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "StRv_0C_Level" } },
				} },
			} },
		} },
	},
	[5] = {	-- Gate Reverb
		{ section = 4, title = "Gate Reverb", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Gate Reverb", cells = { "GtRv_04_GateTime", "GtRv_04_PreDelay", "GtRv_04_Mode", "GtRv_04_Thickness", "GtRv_04_Density", "GtRv_04_AccentDly", "GtRv_04_AccentLevel" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "GtRv_04_Bass", "GtRv_04_Treble" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "GtRv_04_DirectLevel", "GtRv_04_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtRv_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GtRv_0C_LoMidF", "GtRv_0C_LoMidQ", "GtRv_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GtRv_0C_HiMidF", "GtRv_0C_HiMidQ", "GtRv_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GtRv_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtRv_0C_Level" } },
				} },
			} },
		} },
	},
	[6] = {	-- Ambience
		{ section = 5, title = "Ambience", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Ambience", cells = { "Amb_05_PreDelay", "Amb_05_ERDelay", "Amb_05_ERMixLevel", "Amb_05_Diffusion" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "Amb_05_Bass", "Amb_05_Treble" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "Amb_05_DirectLevel", "Amb_05_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Amb_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Amb_0C_LoMidF", "Amb_0C_LoMidQ", "Amb_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Amb_0C_HiMidF", "Amb_0C_HiMidQ", "Amb_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Amb_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Amb_0C_Level" } },
				} },
			} },
		} },
	},
	[7] = {	-- Simple Delay
		{ section = 6, title = "Delay", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Delay", cells = { "SmpD_06_DlyTime", "SmpD_06_Feedback", "SmpD_06_HFDamp", "SmpD_06_LFDamp", "SmpD_06_DirectLevel", "SmpD_06_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "SmpD_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "SmpD_0C_LoMidF", "SmpD_0C_LoMidQ", "SmpD_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "SmpD_0C_HiMidF", "SmpD_0C_HiMidQ", "SmpD_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "SmpD_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "SmpD_0C_Level" } },
				} },
			} },
		} },
	},
	[8] = {	-- Mono Delay
		{ section = 6, title = "Delay", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Delay", cells = { "MnD_06_DlyTime", "MnD_06_Feedback" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "MnD_06_DirectLevel", "MnD_06_EffectLevel" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Tone", cells = { "MnD_06_HFDamp", "MnD_06_LFDamp", "MnD_06_Bass", "MnD_06_Treble" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "MnD_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "MnD_0C_LoMidF", "MnD_0C_LoMidQ", "MnD_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "MnD_0C_HiMidF", "MnD_0C_HiMidQ", "MnD_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "MnD_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "MnD_0C_Level" } },
				} },
			} },
		} },
	},
	[9] = {	-- Modulation Delay
		{ section = 6, title = "Delay", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Delay", cells = { "MdD_06_DlyTime", "MdD_06_Feedback" } },
					{ kind = "controls", title = "Modulation", cells = { "MdD_06_ModWave", "MdD_06_Rate", "MdD_06_Depth", "MdD_06_Polarity" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "MdD_06_HFDamp", "MdD_06_LFDamp", "MdD_06_Bass", "MdD_06_Treble" } },
					{ kind = "controls", title = "Output", cells = { "MdD_06_DirectLevel", "MdD_06_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "MdD_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "MdD_0C_LoMidF", "MdD_0C_LoMidQ", "MdD_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "MdD_0C_HiMidF", "MdD_0C_HiMidQ", "MdD_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "MdD_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "MdD_0C_Level" } },
				} },
			} },
		} },
	},
	[10] = {	-- Stereo Delay
		{ section = 6, title = "Delay", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 952, slots = 1, panels = {
					{ kind = "grid", title = "Channels", columns = { "Left", "Right" }, rows = {
						{ title = "Delay Time", cells = { "StD_06_DlyTimeL", "StD_06_DlyTimeR" } },
						{ title = "Feedback", cells = { "StD_06_FeedbackL", "StD_06_FeedbackR" } },
						{ title = "HF Damp", cells = { "StD_06_HFDampL", "StD_06_HFDampR" } },
						{ title = "LF Damp", cells = { "StD_06_LFDampL", "StD_06_LFDampR" } },
						{ title = "Bass", cells = { "StD_06_BassL", "StD_06_BassR" } },
						{ title = "Treble", cells = { "StD_06_TrebleL", "StD_06_TrebleR" } },
						{ title = "Pan", cells = { "StD_06_PanL", "StD_06_PanR" } },
						{ title = "Direct Level", cells = { "StD_06_DirectLevL", "StD_06_DirectLevR" } },
						{ title = "Effect Level", cells = { "StD_06_EffectLevL", "StD_06_EffectLevR" } },
					} },
				} },
				{ width = 478, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "StD_06_CrossFB" } },
				} },
			} },
		} },
		{ section = 50, title = "EQ L", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "StD_32_LowEQ" } },
						{ title = "Lo-Mid", cells = { "StD_32_LoMidF", "StD_32_LoMidQ", "StD_32_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "StD_32_HiMidF", "StD_32_HiMidQ", "StD_32_HiMidEQ" } },
						{ title = "High", cells = { false, false, "StD_32_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "StD_32_Level" } },
				} },
			} },
		} },
		{ section = 51, title = "EQ R", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "StD_33_LowEQ" } },
						{ title = "Lo-Mid", cells = { "StD_33_LoMidF", "StD_33_LoMidQ", "StD_33_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "StD_33_HiMidF", "StD_33_HiMidQ", "StD_33_HiMidEQ" } },
						{ title = "High", cells = { false, false, "StD_33_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "StD_33_Level" } },
				} },
			} },
		} },
	},
	[11] = {	-- 20 Tap Delay
		{ section = 6, title = "Delay", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Delay", cells = { "TTD_06_FBDelay", "TTD_06_FBLevel" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "TTD_06_Bass", "TTD_06_Treble" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Output", cells = { "TTD_06_DirectLevel", "TTD_06_EffectLevL", "TTD_06_EffectLevR" } },
				} },
			} },
		} },
		{ section = 256, title = "Taps 1-10", density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Taps 1 - 10", columns = { "Delay Time", "Pan", "Level" }, rows = {
						{ title = "Tap 1", cells = { "TTD_06_DlyTime1", "TTD_06_Pan1", "TTD_06_TapLevel1" } },
						{ title = "Tap 2", cells = { "TTD_06_DlyTime2", "TTD_06_Pan2", "TTD_06_TapLevel2" } },
						{ title = "Tap 3", cells = { "TTD_06_DlyTime3", "TTD_06_Pan3", "TTD_06_TapLevel3" } },
						{ title = "Tap 4", cells = { "TTD_06_DlyTime4", "TTD_06_Pan4", "TTD_06_TapLevel4" } },
						{ title = "Tap 5", cells = { "TTD_06_DlyTime5", "TTD_06_Pan5", "TTD_06_TapLevel5" } },
						{ title = "Tap 6", cells = { "TTD_06_DlyTime6", "TTD_06_Pan6", "TTD_06_TapLevel6" } },
						{ title = "Tap 7", cells = { "TTD_06_DlyTime7", "TTD_06_Pan7", "TTD_06_TapLevel7" } },
						{ title = "Tap 8", cells = { "TTD_06_DlyTime8", "TTD_06_Pan8", "TTD_06_TapLevel8" } },
						{ title = "Tap 9", cells = { "TTD_06_DlyTime9", "TTD_06_Pan9", "TTD_06_TapLevel9" } },
						{ title = "Tap 10", cells = { "TTD_06_DlyTime10", "TTD_06_Pan10", "TTD_06_TapLevel10" } },
					} },
				} },
			} },
		} },
		{ section = 257, title = "Taps 11-20", density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Taps 11 - 20", columns = { "Delay Time", "Pan", "Level" }, rows = {
						{ title = "Tap 11", cells = { "TTD_06_DlyTime11", "TTD_06_Pan11", "TTD_06_TapLevel11" } },
						{ title = "Tap 12", cells = { "TTD_06_DlyTime12", "TTD_06_Pan12", "TTD_06_TapLevel12" } },
						{ title = "Tap 13", cells = { "TTD_06_DlyTime13", "TTD_06_Pan13", "TTD_06_TapLevel13" } },
						{ title = "Tap 14", cells = { "TTD_06_DlyTime14", "TTD_06_Pan14", "TTD_06_TapLevel14" } },
						{ title = "Tap 15", cells = { "TTD_06_DlyTime15", "TTD_06_Pan15", "TTD_06_TapLevel15" } },
						{ title = "Tap 16", cells = { "TTD_06_DlyTime16", "TTD_06_Pan16", "TTD_06_TapLevel16" } },
						{ title = "Tap 17", cells = { "TTD_06_DlyTime17", "TTD_06_Pan17", "TTD_06_TapLevel17" } },
						{ title = "Tap 18", cells = { "TTD_06_DlyTime18", "TTD_06_Pan18", "TTD_06_TapLevel18" } },
						{ title = "Tap 19", cells = { "TTD_06_DlyTime19", "TTD_06_Pan19", "TTD_06_TapLevel19" } },
						{ title = "Tap 20", cells = { "TTD_06_DlyTime20", "TTD_06_Pan20", "TTD_06_TapLevel20" } },
					} },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "TTD_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "TTD_0C_LoMidF", "TTD_0C_LoMidQ", "TTD_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "TTD_0C_HiMidF", "TTD_0C_HiMidQ", "TTD_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "TTD_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "TTD_0C_Level" } },
				} },
			} },
		} },
	},
	[12] = {	-- Stereo Chorus
		{ section = 7, title = "Chorus", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "StCh_07_Rate", "StCh_07_Depth", "StCh_07_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "StCh_07_Bass", "StCh_07_Treble" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "StCh_07_DirectLevel", "StCh_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "StCh_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "StCh_0C_LoMidF", "StCh_0C_LoMidQ", "StCh_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "StCh_0C_HiMidF", "StCh_0C_HiMidQ", "StCh_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "StCh_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "StCh_0C_Level" } },
				} },
			} },
		} },
	},
	[13] = {	-- Band Chorus
		{ section = 7, title = "Chorus", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Pre Delay", "Rate", "Depth", "Level" }, rows = {
						{ title = "Low", cells = { "BdCh_07_LoPreDly", "BdCh_07_LowRate", "BdCh_07_LowDepth", "BdCh_07_LowLevel" } },
						{ title = "High", cells = { "BdCh_07_HiPreDly", "BdCh_07_HighRate", "BdCh_07_HighDepth", "BdCh_07_HighLevel" } },
					} },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Chorus", cells = { "BdCh_07_XoverF", "BdCh_07_Bass", "BdCh_07_Treble", "BdCh_07_DirectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "BdCh_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "BdCh_0C_LoMidF", "BdCh_0C_LoMidQ", "BdCh_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "BdCh_0C_HiMidF", "BdCh_0C_HiMidQ", "BdCh_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "BdCh_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "BdCh_0C_Level" } },
				} },
			} },
		} },
	},
	[14] = {	-- Wave Chorus
		{ section = 7, title = "Chorus", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 719, slots = 1, panels = {
					{ kind = "grid", title = "Waves", columns = { "Rate", "Depth" }, rows = {
						{ title = "Tri", cells = { "WvCh_07_TriRate", "WvCh_07_TriDepth" } },
						{ title = "Sin", cells = { "WvCh_07_SinRate", "WvCh_07_SinDepth" } },
						{ title = "Exp", cells = { "WvCh_07_ExpRate", "WvCh_07_ExpDepth" } },
					} },
				} },
				{ width = 711, slots = 2, panels = {
					{ kind = "controls", title = "Chorus", cells = { "WvCh_07_PreDelay", "WvCh_07_Bass", "WvCh_07_Treble", "WvCh_07_DirectLevel", "WvCh_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "WvCh_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "WvCh_0C_LoMidF", "WvCh_0C_LoMidQ", "WvCh_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "WvCh_0C_HiMidF", "WvCh_0C_HiMidQ", "WvCh_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "WvCh_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "WvCh_0C_Level" } },
				} },
			} },
		} },
	},
	[15] = {	-- Super Chorus
		{ section = 7, title = "Chorus", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 710, slots = 2, panels = {
					{ kind = "controls", title = "Chorus", cells = { "SpCh_07_Rate", "SpCh_07_Mode", "SpCh_07_Bass", "SpCh_07_Treble", "SpCh_07_DirectLevel", "SpCh_07_EffectLevel" } },
				} },
				{ width = 720, slots = 1, panels = {
					{ kind = "grid", title = "Stages", columns = { "Depth", "Pre Delay" }, rows = {
						{ title = "Stage 1", cells = { "SpCh_07_Depth", "SpCh_07_PreDelay" } },
						{ title = "Stage 2", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth2", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly2", skip = "SpCh_07_Mode_value != 4" } } },
						{ title = "Stage 3", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth3", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly3", skip = "SpCh_07_Mode_value != 4" } } },
						{ title = "Stage 4", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth4", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly4", skip = "SpCh_07_Mode_value != 4" } } },
						{ title = "Stage 5", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth5", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly5", skip = "SpCh_07_Mode_value != 4" } } },
						{ title = "Stage 6", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth6", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly6", skip = "SpCh_07_Mode_value != 4" } } },
						{ title = "Stage 7", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth7", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly7", skip = "SpCh_07_Mode_value != 4" } } },
						{ title = "Stage 8", hidden = "SpCh_07_Mode_value != 4", cells = { { "SpCh_07_Depth8", skip = "SpCh_07_Mode_value != 4" }, { "SpCh_07_PreDly8", skip = "SpCh_07_Mode_value != 4" } } },
					} },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "SpCh_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "SpCh_0C_LoMidF", "SpCh_0C_LoMidQ", "SpCh_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "SpCh_0C_HiMidF", "SpCh_0C_HiMidQ", "SpCh_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "SpCh_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "SpCh_0C_Level" } },
				} },
			} },
		} },
	},
	[16] = {	-- Pitch Shift
		{ section = 16, title = "Pitch Shifter", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Pitch Shifter", cells = { "PS_10_Voice", "PS_10_Bass", "PS_10_Treble", "PS_10_DirectDly", "PS_10_DirectLevel", "PS_10_EffectLevel" } },
				} },
			} },
		} },
		{ section = 256, title = "Voices", density = 2, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Voices", columns = { "Pre Delay", "Mode", "Pitch", "Fine", "Feedback", "Pan", "Level" }, rows = {
						{ title = "PS1", cells = { "PS_37_PreDelay", "PS_37_Mode", "PS_37_Pitch", "PS_37_Fine", "PS_37_Feedback", "PS_37_Pan", "PS_37_Level" } },
						{ title = "PS2", hidden = "1 > PS_10_Voice_value", cells = { { "PS_38_PreDelay", skip = "1 > PS_10_Voice_value" }, { "PS_38_Mode", skip = "1 > PS_10_Voice_value" }, { "PS_38_Pitch", skip = "1 > PS_10_Voice_value" }, { "PS_38_Fine", skip = "1 > PS_10_Voice_value" }, false, { "PS_38_Pan", skip = "1 > PS_10_Voice_value" }, { "PS_38_Level", skip = "1 > PS_10_Voice_value" } } },
						{ title = "PS3", hidden = "2 > PS_10_Voice_value", cells = { { "PS_39_PreDelay", skip = "2 > PS_10_Voice_value" }, { "PS_39_Mode", skip = "2 > PS_10_Voice_value" }, { "PS_39_Pitch", skip = "2 > PS_10_Voice_value" }, { "PS_39_Fine", skip = "2 > PS_10_Voice_value" }, false, { "PS_39_Pan", skip = "2 > PS_10_Voice_value" }, { "PS_39_Level", skip = "2 > PS_10_Voice_value" } } },
						{ title = "PS4", hidden = "3 > PS_10_Voice_value", cells = { { "PS_3A_PreDelay", skip = "3 > PS_10_Voice_value" }, { "PS_3A_Mode", skip = "3 > PS_10_Voice_value" }, { "PS_3A_Pitch", skip = "3 > PS_10_Voice_value" }, { "PS_3A_Fine", skip = "3 > PS_10_Voice_value" }, false, { "PS_3A_Pan", skip = "3 > PS_10_Voice_value" }, { "PS_3A_Level", skip = "3 > PS_10_Voice_value" } } },
						{ title = "PS5", hidden = "4 > PS_10_Voice_value", cells = { { "PS_3B_PreDelay", skip = "4 > PS_10_Voice_value" }, { "PS_3B_Mode", skip = "4 > PS_10_Voice_value" }, { "PS_3B_Pitch", skip = "4 > PS_10_Voice_value" }, { "PS_3B_Fine", skip = "4 > PS_10_Voice_value" }, false, { "PS_3B_Pan", skip = "4 > PS_10_Voice_value" }, { "PS_3B_Level", skip = "4 > PS_10_Voice_value" } } },
						{ title = "PS6", hidden = "5 > PS_10_Voice_value", cells = { { "PS_3C_PreDelay", skip = "5 > PS_10_Voice_value" }, { "PS_3C_Mode", skip = "5 > PS_10_Voice_value" }, { "PS_3C_Pitch", skip = "5 > PS_10_Voice_value" }, { "PS_3C_Fine", skip = "5 > PS_10_Voice_value" }, false, { "PS_3C_Pan", skip = "5 > PS_10_Voice_value" }, { "PS_3C_Level", skip = "5 > PS_10_Voice_value" } } },
						{ title = "PS7", hidden = "6 > PS_10_Voice_value", cells = { { "PS_3D_PreDelay", skip = "6 > PS_10_Voice_value" }, { "PS_3D_Mode", skip = "6 > PS_10_Voice_value" }, { "PS_3D_Pitch", skip = "6 > PS_10_Voice_value" }, { "PS_3D_Fine", skip = "6 > PS_10_Voice_value" }, false, { "PS_3D_Pan", skip = "6 > PS_10_Voice_value" }, { "PS_3D_Level", skip = "6 > PS_10_Voice_value" } } },
						{ title = "PS8", hidden = "7 > PS_10_Voice_value", cells = { { "PS_3E_PreDelay", skip = "7 > PS_10_Voice_value" }, { "PS_3E_Mode", skip = "7 > PS_10_Voice_value" }, { "PS_3E_Pitch", skip = "7 > PS_10_Voice_value" }, { "PS_3E_Fine", skip = "7 > PS_10_Voice_value" }, false, { "PS_3E_Pan", skip = "7 > PS_10_Voice_value" }, { "PS_3E_Level", skip = "7 > PS_10_Voice_value" } } },
						{ title = "PS9", hidden = "8 > PS_10_Voice_value", cells = { { "PS_3F_PreDelay", skip = "8 > PS_10_Voice_value" }, { "PS_3F_Mode", skip = "8 > PS_10_Voice_value" }, { "PS_3F_Pitch", skip = "8 > PS_10_Voice_value" }, { "PS_3F_Fine", skip = "8 > PS_10_Voice_value" }, false, { "PS_3F_Pan", skip = "8 > PS_10_Voice_value" }, { "PS_3F_Level", skip = "8 > PS_10_Voice_value" } } },
						{ title = "PS10", hidden = "9 > PS_10_Voice_value", cells = { { "PS_40_PreDelay", skip = "9 > PS_10_Voice_value" }, { "PS_40_Mode", skip = "9 > PS_10_Voice_value" }, { "PS_40_Pitch", skip = "9 > PS_10_Voice_value" }, { "PS_40_Fine", skip = "9 > PS_10_Voice_value" }, false, { "PS_40_Pan", skip = "9 > PS_10_Voice_value" }, { "PS_40_Level", skip = "9 > PS_10_Voice_value" } } },
						{ title = "PS11", hidden = "10 > PS_10_Voice_value", cells = { { "PS_41_PreDelay", skip = "10 > PS_10_Voice_value" }, { "PS_41_Mode", skip = "10 > PS_10_Voice_value" }, { "PS_41_Pitch", skip = "10 > PS_10_Voice_value" }, { "PS_41_Fine", skip = "10 > PS_10_Voice_value" }, false, { "PS_41_Pan", skip = "10 > PS_10_Voice_value" }, { "PS_41_Level", skip = "10 > PS_10_Voice_value" } } },
						{ title = "PS12", hidden = "11 > PS_10_Voice_value", cells = { { "PS_42_PreDelay", skip = "11 > PS_10_Voice_value" }, { "PS_42_Mode", skip = "11 > PS_10_Voice_value" }, { "PS_42_Pitch", skip = "11 > PS_10_Voice_value" }, { "PS_42_Fine", skip = "11 > PS_10_Voice_value" }, false, { "PS_42_Pan", skip = "11 > PS_10_Voice_value" }, { "PS_42_Level", skip = "11 > PS_10_Voice_value" } } },
					} },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "PS_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "PS_0C_LoMidF", "PS_0C_LoMidQ", "PS_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "PS_0C_HiMidF", "PS_0C_HiMidQ", "PS_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "PS_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "PS_0C_Level" } },
				} },
			} },
		} },
	},
	[17] = {	-- Stereo Pitch Shift
		{ section = 16, title = "Pitch Shifter", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 710, slots = 2, panels = {
					{ kind = "controls", title = "Pitch Shifter", cells = { "SPS_10_StereoLink", "SPS_10_Bass", "SPS_10_Treble" } },
				} },
				{ width = 720, slots = 1, panels = {
					{ kind = "grid", title = "Output", columns = { "Left", "Right" }, rows = {
						{ title = "Direct Dly", cells = { "SPS_10_DirectDly", { "SPS_10_DirectDlyR", skip = "SPS_10_StereoLink_value != 0" } } },
						{ title = "Direct Level", cells = { "SPS_10_DirectLevel", { "SPS_10_DirectLevR", skip = "SPS_10_StereoLink_value != 0" } } },
						{ title = "Effect Level", cells = { "SPS_10_EffectLevel", { "SPS_10_EffectLevR", skip = "SPS_10_StereoLink_value != 0" } } },
					} },
				} },
			} },
		} },
		{ section = 256, title = "Voices", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Voices", columns = { "Pre Delay", "Mode", "Pitch", "Fine", "Feedback", "Level" }, rows = {
						{ title = "PS1 L", cells = { "SPS_37_PreDelay", "SPS_37_Mode", "SPS_37_Pitch", "SPS_37_Fine", "SPS_37_Feedback", "SPS_37_Level" } },
						{ title = "PS1 R", hidden = "SPS_10_StereoLink_value != 0", cells = { { "SPS_37_PreDelayR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_37_ModeR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_37_PitchR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_37_FineR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_37_FeedbackR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_37_LevelR", skip = "SPS_10_StereoLink_value != 0" } } },
						{ title = "PS2 L", cells = { "SPS_38_PreDelay", "SPS_38_Mode", "SPS_38_Pitch", "SPS_38_Fine", false, "SPS_38_Level" } },
						{ title = "PS2 R", hidden = "SPS_10_StereoLink_value != 0", cells = { { "SPS_38_PreDelayR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_38_ModeR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_38_PitchR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_38_FineR", skip = "SPS_10_StereoLink_value != 0" }, false, { "SPS_38_LevelR", skip = "SPS_10_StereoLink_value != 0" } } },
						{ title = "PS3 L", cells = { "SPS_39_PreDelay", "SPS_39_Mode", "SPS_39_Pitch", "SPS_39_Fine", false, "SPS_39_Level" } },
						{ title = "PS3 R", hidden = "SPS_10_StereoLink_value != 0", cells = { { "SPS_39_PreDelayR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_39_ModeR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_39_PitchR", skip = "SPS_10_StereoLink_value != 0" }, { "SPS_39_FineR", skip = "SPS_10_StereoLink_value != 0" }, false, { "SPS_39_LevelR", skip = "SPS_10_StereoLink_value != 0" } } },
					} },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "SPS_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "SPS_0C_LoMidF", "SPS_0C_LoMidQ", "SPS_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "SPS_0C_HiMidF", "SPS_0C_HiMidQ", "SPS_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "SPS_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "SPS_0C_Level" } },
				} },
			} },
		} },
	},
	[18] = {	-- Stereo Phaser
		{ section = 18, title = "Phaser", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Phaser", cells = { "StPh_12_Mode", "StPh_12_EffectLevel" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "StPh_12_Bass", "StPh_12_Treble" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Modulation", cells = { "StPh_12_Rate", "StPh_12_Depth", "StPh_12_Manual", "StPh_12_Resonance", "StPh_12_Separation", "StPh_12_Step", { "StPh_12_StepRate", skip = "StPh_12_Step_value != 1" } } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Delay", cells = { "StPh_06_DlyTime", "StPh_06_Feedback", "StPh_06_Level" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "StPh_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "StPh_0C_LoMidF", "StPh_0C_LoMidQ", "StPh_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "StPh_0C_HiMidF", "StPh_0C_HiMidQ", "StPh_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "StPh_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "StPh_0C_Level" } },
				} },
			} },
		} },
	},
	[19] = {	-- Stereo Flanger
		{ section = 19, title = "Flanger", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Flanger", cells = { "StFl_13_Rate", "StFl_13_Depth", "StFl_13_Manual", "StFl_13_Resonance", "StFl_13_Separation", "StFl_13_StepMode", { "StFl_13_StepRate", skip = "StFl_13_StepMode_value == 0" }, "StFl_13_EffectLevel" } },
				} },
			} },
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "StFl_13_Bass", "StFl_13_Treble" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "StFl_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "StFl_0C_LoMidF", "StFl_0C_LoMidQ", "StFl_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "StFl_0C_HiMidF", "StFl_0C_HiMidQ", "StFl_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "StFl_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "StFl_0C_Level" } },
				} },
			} },
		} },
	},
	[20] = {	-- Vocoder 1
		{ section = 46, title = "Vocoder", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 707, slots = 2, panels = {
					{ kind = "controls", title = "Vocoder", cells = { "Vc1_2E_Mode", "Vc1_2E_Sens", "Vc1_2E_GateThresh", "Vc1_2E_MicHPF", "Vc1_2E_NSThresh" } },
				} },
				{ width = 723, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "Vc1_2E_MicMix", "Vc1_2E_VCLevel" } },
					{ kind = "bank", title = "Voice Character", columns = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10" }, cells = { "Vc1_2E_VoiceChar1", "Vc1_2E_VoiceChar2", "Vc1_2E_VoiceChar3", "Vc1_2E_VoiceChar4", "Vc1_2E_VoiceChar5", "Vc1_2E_VoiceChar6", "Vc1_2E_VoiceChar7", "Vc1_2E_VoiceChar8", "Vc1_2E_VoiceChar9", "Vc1_2E_VoiceChar10" } },
				} },
			} },
		} },
		{ section = 256, title = "Mic Input", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Distortion", cells = { "Vc1_2E_Distortion", { "Vc1_2E_Drive", skip = "Vc1_2E_Distortion_value != 1" }, { "Vc1_2E_DSLevel", skip = "Vc1_2E_Distortion_value != 1" } } },
					{ kind = "controls", title = "Mic Limiter", cells = { "Vc1_2E_MicLimiter", { "Vc1_2E_Threshold", skip = "Vc1_2E_MicLimiter_value != 1" }, { "Vc1_2E_LimiterLev", skip = "Vc1_2E_MicLimiter_value != 1" } } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Mic EQ", cells = { "Vc1_2E_MicEQ", { "Vc1_2E_LowEQ", skip = "Vc1_2E_MicEQ_value != 1" }, { "Vc1_2E_MidF", skip = "Vc1_2E_MicEQ_value != 1" }, { "Vc1_2E_MidQ", skip = "Vc1_2E_MicEQ_value != 1" }, { "Vc1_2E_MidEQ", skip = "Vc1_2E_MicEQ_value != 1" }, { "Vc1_2E_HighEQ", skip = "Vc1_2E_MicEQ_value != 1" }, { "Vc1_2E_EQLevel", skip = "Vc1_2E_MicEQ_value != 1" } } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Vc1_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Vc1_0C_LoMidF", "Vc1_0C_LoMidQ", "Vc1_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Vc1_0C_HiMidF", "Vc1_0C_HiMidQ", "Vc1_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Vc1_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Vc1_0C_Level" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "Vc1_06_DlyTimeL", "Vc1_06_DlyTimeC", "Vc1_06_DlyTimeR" } },
						{ title = "Level", cells = { "Vc1_06_LevelL", "Vc1_06_LevelC", "Vc1_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "Vc1_06_Feedback", "Vc1_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "Vc1_07_Mode", "Vc1_07_Rate", "Vc1_07_Depth", "Vc1_07_PreDelay", "Vc1_07_LPFilter", "Vc1_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Vc1_03_Mode", "Vc1_03_RevTime", "Vc1_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "Vc1_03_HPFilter", "Vc1_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "Vc1_03_DirectLevel", "Vc1_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[21] = {	-- Vocoder 2
		{ section = 46, title = "Vocoder", switch = { "IndvOnOff_Lo", 0 }, density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 855, slots = 3, panels = {
					{ kind = "controls", title = "Vocoder", cells = { "Vc2_2E_Mode", "Vc2_2E_Sens", "Vc2_2E_GateThresh", "Vc2_2E_MicHPF", "Vc2_2E_NSThresh" } },
				} },
				{ width = 575, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "Vc2_2E_MicMix", "Vc2_2E_VCLevel" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "bank", title = "Voice Character", columns = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21" }, cells = { "Vc2_2E_VoiceChar1", "Vc2_2E_VoiceChar2", "Vc2_2E_VoiceChar3", "Vc2_2E_VoiceChar4", "Vc2_2E_VoiceChar5", "Vc2_2E_VoiceChar6", "Vc2_2E_VoiceChar7", "Vc2_2E_VoiceChar8", "Vc2_2E_VoiceChar9", "Vc2_2E_VoiceChar10", "Vc2_2E_VoiceChar11", "Vc2_2E_VoiceChar12", "Vc2_2E_VoiceChar13", "Vc2_2E_VoiceChar14", "Vc2_2E_VoiceChar15", "Vc2_2E_VoiceChar16", "Vc2_2E_VoiceChar17", "Vc2_2E_VoiceChar18", "Vc2_2E_VoiceChar19", "Vc2_2E_VoiceChar20", "Vc2_2E_VoiceChar21" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "Vc2_07_Mode", "Vc2_07_Rate", "Vc2_07_Depth", "Vc2_07_PreDelay", "Vc2_07_LPFilter", "Vc2_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Vc2_03_RevTime", "Vc2_03_PreDelay", "Vc2_03_HPFilter", "Vc2_03_LPFilter", "Vc2_03_DirectLevel", "Vc2_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[22] = {	-- Keyboard Multi
		{ section = 48, title = "Ring Mod", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ring Modulator", cells = { "KbM_30_ModulationF", "KbM_30_DirectLevel", "KbM_30_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "KbM_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "KbM_0C_LoMidF", "KbM_0C_LoMidQ", "KbM_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "KbM_0C_HiMidF", "KbM_0C_HiMidQ", "KbM_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "KbM_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "KbM_0C_HPFilter", "KbM_0C_LPFilter", "KbM_0C_Level" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "KbM_0F_Threshold", "KbM_0F_Release", "KbM_0F_Level" } },
				} },
			} },
		} },
		{ section = 16, title = "Pitch Shift", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Pitch Shifter", cells = { "KbM_10_Mode", "KbM_10_Pitch", "KbM_10_Fine", "KbM_10_PreDelay", "KbM_10_Feedback" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "KbM_10_DirectLevel", "KbM_10_EffectLevel" } },
				} },
			} },
		} },
		{ section = 18, title = "Phaser", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Phaser", cells = { "KbM_12_Mode", "KbM_12_Rate", "KbM_12_Depth", "KbM_12_Manual", "KbM_12_Resonance", "KbM_12_Step", { "KbM_12_StepRate", skip = "KbM_12_Step_value != 1" } } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "KbM_06_DlyTimeL", "KbM_06_DlyTimeC", "KbM_06_DlyTimeR" } },
						{ title = "Level", cells = { "KbM_06_LevelL", "KbM_06_LevelC", "KbM_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "KbM_06_Feedback", "KbM_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "KbM_07_Mode", "KbM_07_Rate", "KbM_07_Depth", "KbM_07_PreDelay", "KbM_07_LPFilter", "KbM_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "KbM_03_Mode", "KbM_03_RevTime", "KbM_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "KbM_03_HPFilter", "KbM_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "KbM_03_DirectLevel", "KbM_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[23] = {	-- Rotary Multi
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "RtM_0B_Mode", "RtM_0B_Drive", "RtM_0B_Level" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "RtM_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "RtM_0C_LoMidF", "RtM_0C_LoMidQ", "RtM_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "RtM_0C_HiMidF", "RtM_0C_HiMidQ", "RtM_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "RtM_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "RtM_0C_Level" } },
				} },
			} },
		} },
		{ section = 49, title = "Rotary", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Rotary", cells = { "RtM_31_Speed", "RtM_31_Separation" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Rotors", columns = { "Rate Fast", "Rate Slow", "Rise Time", "Fall Time", "Level" }, rows = {
						{ title = "Low", cells = { "RtM_31_LoRateFast", "RtM_31_LoRateSlow", "RtM_31_LoRiseTime", "RtM_31_LoFallTime", "RtM_31_LowLevel" } },
						{ title = "High", cells = { "RtM_31_HiRateFast", "RtM_31_HiRateSlow", "RtM_31_HiRiseTime", "RtM_31_HiFallTime", "RtM_31_HighLevel" } },
					} },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "RtM_0F_Threshold", "RtM_0F_Release", "RtM_0F_Level" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "RtM_03_RevTime", "RtM_03_PreDelay", "RtM_03_HPFilter", "RtM_03_LPFilter", "RtM_03_DirectLevel", "RtM_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[24] = {	-- Rhodes Multi
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "RhM_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "RhM_0C_LoMidF", "RhM_0C_LoMidQ", "RhM_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "RhM_0C_HiMidF", "RhM_0C_HiMidQ", "RhM_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "RhM_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "RhM_0C_HPFilter", "RhM_0C_LPFilter", "RhM_0C_Level" } },
				} },
			} },
		} },
		{ section = 13, title = "Enhancer", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Enhancer", cells = { "RhM_0D_Sens", "RhM_0D_Freq", "RhM_0D_MixLevel", "RhM_0D_LoMixLevel", "RhM_0D_Level" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "RhM_0F_Threshold", "RhM_0F_Release", "RhM_0F_Level" } },
				} },
			} },
		} },
		{ section = 18, title = "Phaser", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Phaser", cells = { "RhM_12_Mode", "RhM_12_Rate", "RhM_12_Depth", "RhM_12_Manual", "RhM_12_Resonance", "RhM_12_Step", { "RhM_12_StepRate", skip = "RhM_12_Step_value != 1" } } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "RhM_06_DlyTimeL", "RhM_06_DlyTimeC", "RhM_06_DlyTimeR" } },
						{ title = "Level", cells = { "RhM_06_LevelL", "RhM_06_LevelC", "RhM_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "RhM_06_Feedback", "RhM_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "RhM_07_Mode", "RhM_07_Rate", "RhM_07_Depth", "RhM_07_PreDelay", "RhM_07_LPFilter", "RhM_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 20, title = "Pan/Trem", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Pan/Tremolo", cells = { "RhM_14_Mode", "RhM_14_ModWave", "RhM_14_Rate", "RhM_14_Depth", "RhM_14_Bal" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "RhM_03_Mode", "RhM_03_RevTime", "RhM_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "RhM_03_HPFilter", "RhM_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "RhM_03_DirectLevel", "RhM_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[25] = {	-- Guitar Multi 1
		{ section = 8, title = "Slow Gear", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Slow Gear", cells = { "GtM1_08_Mode", { "GtM1_08_Sens", skip = "GtM1_08_Mode_value != 1" }, "GtM1_08_Attack", { "GtM1_08_Trigger", skip = "GtM1_08_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 9, title = "Comp/Limiter", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Comp/Limiter", cells = { "GtM1_09_Mode", "GtM1_09_Tone", "GtM1_09_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "GtM1_09_Mode_value != 1 && GtM1_09_Mode_value != 0", cells = { { "GtM1_09_Sustain", skip = "GtM1_09_Mode_value != 1" }, { "GtM1_09_Attack", skip = "GtM1_09_Mode_value != 1" }, { "GtM1_09_Threshold", skip = "GtM1_09_Mode_value != 0" }, { "GtM1_09_Release", skip = "GtM1_09_Mode_value != 0" }, { "GtM1_09_Ratio", skip = "GtM1_09_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 10, title = "Auto Wah", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Auto Wah", cells = { "GtM1_0A_Mode", "GtM1_0A_Sens", "GtM1_0A_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Modulation", cells = { "GtM1_0A_Polarity", "GtM1_0A_Manual", "GtM1_0A_Peak", "GtM1_0A_Rate", "GtM1_0A_Depth" } },
				} },
			} },
		} },
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "GtM1_0B_Mode", "GtM1_0B_Gain", "GtM1_0B_Drive", "GtM1_0B_Tone", "GtM1_0B_Level" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtM1_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GtM1_0C_LoMidF", "GtM1_0C_LoMidQ", "GtM1_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GtM1_0C_HiMidF", "GtM1_0C_HiMidQ", "GtM1_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GtM1_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM1_0C_Level" } },
				} },
			} },
		} },
		{ section = 13, title = "Enhancer", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Enhancer", cells = { "GtM1_0D_Sens", "GtM1_0D_Freq", "GtM1_0D_MixLevel", "GtM1_0D_Level" } },
				} },
			} },
		} },
		{ section = 14, title = "Amp Sim", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Guitar Amp Sim", cells = { "GtM1_0E_Mode" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "GtM1_0F_Threshold", "GtM1_0F_Release", "GtM1_0F_Level" } },
				} },
			} },
		} },
		{ section = 16, title = "Pitch Shift", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Pitch Shifter", cells = { "GtM1_10_Mode", "GtM1_10_Pitch", "GtM1_10_Fine", "GtM1_10_PreDelay", "GtM1_10_Feedback" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM1_10_DirectLevel", "GtM1_10_EffectLevel" } },
				} },
			} },
		} },
		{ section = 17, title = "Vibrato", switch = { "IndvOnOff_Hi", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Vibrato", cells = { "GtM1_11_Trigger", "GtM1_11_Rate", "GtM1_11_Depth", "GtM1_11_RiseTime" } },
				} },
			} },
		} },
		{ section = 18, title = "Phaser", switch = { "IndvOnOff_Hi", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Phaser", cells = { "GtM1_12_Mode", "GtM1_12_Rate", "GtM1_12_Depth", "GtM1_12_Manual", "GtM1_12_Resonance", "GtM1_12_Step", { "GtM1_12_StepRate", skip = "GtM1_12_Step_value != 1" } } },
				} },
			} },
		} },
		{ section = 19, title = "Flanger", switch = { "IndvOnOff_Hi", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Modulation", cells = { "GtM1_13_Rate", "GtM1_13_Depth", "GtM1_13_Manual", "GtM1_13_Resonance" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Hi", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "GtM1_06_DlyTimeL", "GtM1_06_DlyTimeC", "GtM1_06_DlyTimeR" } },
						{ title = "Level", cells = { "GtM1_06_LevelL", "GtM1_06_LevelC", "GtM1_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "GtM1_06_Feedback", "GtM1_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Hi", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "GtM1_07_Mode", "GtM1_07_Rate", "GtM1_07_Depth", "GtM1_07_PreDelay", "GtM1_07_LPFilter", "GtM1_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 20, title = "Pan/Trem", switch = { "IndvOnOff_Hi", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Pan/Tremolo", cells = { "GtM1_14_Mode", "GtM1_14_ModWave", "GtM1_14_Rate", "GtM1_14_Depth", "GtM1_14_Bal" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Hi", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "GtM1_03_Mode", "GtM1_03_RevTime", "GtM1_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "GtM1_03_HPFilter", "GtM1_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM1_03_DirectLevel", "GtM1_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[26] = {	-- Guitar Multi 2
		{ section = 28, title = "Feedbacker", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Feedbacker", cells = { "GtM2_1C_RiseTime", "GtM2_1C_VibRate", "GtM2_1C_VibDepth", "GtM2_1C_Level", "GtM2_1C_Plus1octLevel", "GtM2_1C_Trigger" } },
				} },
			} },
		} },
		{ section = 9, title = "Comp/Limiter", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Comp/Limiter", cells = { "GtM2_09_Mode", "GtM2_09_Tone", "GtM2_09_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "GtM2_09_Mode_value != 1 && GtM2_09_Mode_value != 0", cells = { { "GtM2_09_Sustain", skip = "GtM2_09_Mode_value != 1" }, { "GtM2_09_Attack", skip = "GtM2_09_Mode_value != 1" }, { "GtM2_09_Threshold", skip = "GtM2_09_Mode_value != 0" }, { "GtM2_09_Release", skip = "GtM2_09_Mode_value != 0" }, { "GtM2_09_Ratio", skip = "GtM2_09_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 26, title = "Pitch Shift 1", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Pitch Shifter 1", cells = { "GtM2_1A_Mode", "GtM2_1A_Pitch", "GtM2_1A_Fine", "GtM2_1A_DirectLevel", "GtM2_1A_EffectLevel" } },
				} },
			} },
		} },
		{ section = 25, title = "Pre EQ", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtM2_19_LowEQ" } },
						{ title = "Mid", cells = { "GtM2_19_MidF", "GtM2_19_MidQ", "GtM2_19_MidEQ" } },
						{ title = "High", cells = { false, false, "GtM2_19_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM2_19_Level" } },
				} },
			} },
		} },
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "GtM2_0B_Mode", "GtM2_0B_Gain", "GtM2_0B_Drive", "GtM2_0B_Tone", "GtM2_0B_Level" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtM2_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GtM2_0C_LoMidF", "GtM2_0C_LoMidQ", "GtM2_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GtM2_0C_HiMidF", "GtM2_0C_HiMidQ", "GtM2_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GtM2_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM2_0C_Level" } },
				} },
			} },
		} },
		{ section = 14, title = "Amp Sim", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Guitar Amp Sim", cells = { "GtM2_0E_Mode" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "GtM2_0F_Threshold", "GtM2_0F_Release", "GtM2_0F_Level" } },
				} },
			} },
		} },
		{ section = 27, title = "Pitch Shift 2", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Voices", columns = { "Pre Delay", "Mode", "Pitch", "Fine", "Feedback", "Pan", "Level" }, rows = {
						{ title = "PS1", cells = { "GtM2_1B_PS1PreDly", "GtM2_1B_PS1Mode", "GtM2_1B_PS1Pitch", "GtM2_1B_PS1Fine", "GtM2_1B_PS1Feedback", "GtM2_1B_PS1Pan", "GtM2_1B_PS1Level" } },
						{ title = "PS2", cells = { "GtM2_1B_PS2PreDly", "GtM2_1B_PS2Mode", "GtM2_1B_PS2Pitch", "GtM2_1B_PS2Fine", false, "GtM2_1B_PS2Pan", "GtM2_1B_PS2Level" } },
						{ title = "PS3", cells = { "GtM2_1B_PS3PreDly", "GtM2_1B_PS3Mode", "GtM2_1B_PS3Pitch", "GtM2_1B_PS3Fine", false, "GtM2_1B_PS3Pan", "GtM2_1B_PS3Level" } },
						{ title = "PS4", cells = { "GtM2_1B_PS4PreDly", "GtM2_1B_PS4Mode", "GtM2_1B_PS4Pitch", "GtM2_1B_PS4Fine", false, "GtM2_1B_PS4Pan", "GtM2_1B_PS4Level" } },
					} },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM2_1B_DirectDly", "GtM2_1B_DirPan", "GtM2_1B_DirectLevel" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Hi", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "GtM2_06_DlyTimeL", "GtM2_06_DlyTimeC", "GtM2_06_DlyTimeR" } },
						{ title = "Level", cells = { "GtM2_06_LevelL", "GtM2_06_LevelC", "GtM2_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "GtM2_06_Feedback", "GtM2_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Hi", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "GtM2_07_Mode", "GtM2_07_Rate", "GtM2_07_Depth", "GtM2_07_PreDelay", "GtM2_07_LPFilter", "GtM2_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Hi", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "GtM2_03_Mode", "GtM2_03_RevTime", "GtM2_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "GtM2_03_HPFilter", "GtM2_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM2_03_DirectLevel", "GtM2_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[27] = {	-- Guitar Multi 3
		{ section = 9, title = "Comp/Limiter", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Comp/Limiter", cells = { "GtM3_09_Mode", "GtM3_09_Tone", "GtM3_09_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "GtM3_09_Mode_value != 1 && GtM3_09_Mode_value != 0", cells = { { "GtM3_09_Sustain", skip = "GtM3_09_Mode_value != 1" }, { "GtM3_09_Attack", skip = "GtM3_09_Mode_value != 1" }, { "GtM3_09_Threshold", skip = "GtM3_09_Mode_value != 0" }, { "GtM3_09_Release", skip = "GtM3_09_Mode_value != 0" }, { "GtM3_09_Ratio", skip = "GtM3_09_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 10, title = "Auto Wah", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Auto Wah", cells = { "GtM3_0A_Mode", "GtM3_0A_Sens", "GtM3_0A_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Modulation", cells = { "GtM3_0A_Polarity", "GtM3_0A_Manual", "GtM3_0A_Peak", "GtM3_0A_Rate", "GtM3_0A_Depth" } },
				} },
			} },
		} },
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "GtM3_0B_Mode", "GtM3_0B_Gain", "GtM3_0B_Drive", "GtM3_0B_Tone", "GtM3_0B_Level" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtM3_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GtM3_0C_LoMidF", "GtM3_0C_LoMidQ", "GtM3_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GtM3_0C_HiMidF", "GtM3_0C_HiMidQ", "GtM3_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GtM3_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM3_0C_Level" } },
				} },
			} },
		} },
		{ section = 14, title = "Amp Sim", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Guitar Amp Sim", cells = { "GtM3_0E_Mode" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "GtM3_0F_Threshold", "GtM3_0F_Release", "GtM3_0F_Level" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 5 }, density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 839, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Delay Time", "Pan", "Level" }, rows = {
						{ title = "Tap 1", cells = { "GtM3_06_DlyTime1", "GtM3_06_Pan1", "GtM3_06_TapLevel1" } },
						{ title = "Tap 2", cells = { "GtM3_06_DlyTime2", "GtM3_06_Pan2", "GtM3_06_TapLevel2" } },
						{ title = "Tap 3", cells = { "GtM3_06_DlyTime3", "GtM3_06_Pan3", "GtM3_06_TapLevel3" } },
						{ title = "Tap 4", cells = { "GtM3_06_DlyTime4", "GtM3_06_Pan4", "GtM3_06_TapLevel4" } },
					} },
				} },
				{ width = 591, slots = 2, panels = {
					{ kind = "controls", title = "Ducking", cells = { "GtM3_06_Ducking", { "GtM3_06_DuckSens", skip = "GtM3_06_Ducking_value != 1" }, { "GtM3_06_DuckDepth", skip = "GtM3_06_Ducking_value != 1" }, { "GtM3_06_RiseTime", skip = "GtM3_06_Ducking_value != 1" } } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Delay", cells = { "GtM3_06_Feedback", "GtM3_06_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM3_06_DirPan", "GtM3_06_DirectLevel" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "GtM3_07_Mode", "GtM3_07_Rate", "GtM3_07_Depth", "GtM3_07_PreDelay", "GtM3_07_LPFilter", "GtM3_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "GtM3_03_RevTime", "GtM3_03_PreDelay", "GtM3_03_HPFilter", "GtM3_03_LPFilter", "GtM3_03_DirectLevel", "GtM3_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[28] = {	-- Guitar Multi 4
		{ section = 30, title = "CH1 Comp/Limiter", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Ch1 Comp/Limiter", cells = { "GtM4_1E_Mode", "GtM4_1E_Tone", "GtM4_1E_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "GtM4_1E_Mode_value != 1 && GtM4_1E_Mode_value != 0", cells = { { "GtM4_1E_Sustain", skip = "GtM4_1E_Mode_value != 1" }, { "GtM4_1E_Attack", skip = "GtM4_1E_Mode_value != 1" }, { "GtM4_1E_Threshold", skip = "GtM4_1E_Mode_value != 0" }, { "GtM4_1E_Release", skip = "GtM4_1E_Mode_value != 0" }, { "GtM4_1E_Ratio", skip = "GtM4_1E_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 31, title = "CH1 EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtM4_1F_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GtM4_1F_LoMidF", "GtM4_1F_LoMidQ", "GtM4_1F_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GtM4_1F_HiMidF", "GtM4_1F_HiMidQ", "GtM4_1F_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GtM4_1F_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM4_1F_Level" } },
				} },
			} },
		} },
		{ section = 32, title = "CH1 Amp Sim", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Ch1 Gt Amp Sim", cells = { "GtM4_20_Mode" } },
				} },
			} },
		} },
		{ section = 33, title = "Ch1 N Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch1 N Suppressor", cells = { "GtM4_21_Threshold", "GtM4_21_Release", "GtM4_21_Level" } },
				} },
			} },
		} },
		{ section = 34, title = "CH1 Delay", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "GtM4_22_DlyTimeL", "GtM4_22_DlyTimeC", "GtM4_22_DlyTimeR" } },
						{ title = "Level", cells = { "GtM4_22_LevelL", "GtM4_22_LevelC", "GtM4_22_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Ch1 Delay", cells = { "GtM4_22_Feedback", "GtM4_22_LPFilter" } },
				} },
			} },
		} },
		{ section = 35, title = "CH1 Chorus", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch1 Chorus", cells = { "GtM4_23_Mode", "GtM4_23_Rate", "GtM4_23_Depth", "GtM4_23_PreDelay", "GtM4_23_LPFilter", "GtM4_23_EffectLevel" } },
				} },
			} },
		} },
		{ section = 36, title = "CH1 Reverb", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch1 Reverb", cells = { "GtM4_24_RevTime", "GtM4_24_PreDelay", "GtM4_24_HPFilter", "GtM4_24_LPFilter", "GtM4_24_DirectLevel", "GtM4_24_EffectLevel" } },
				} },
			} },
		} },
		{ section = 37, title = "CH2 OD/Dist", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch2 OD/Dist", cells = { "GtM4_25_Mode", "GtM4_25_Gain", "GtM4_25_Drive", "GtM4_25_Tone", "GtM4_25_Level" } },
				} },
			} },
		} },
		{ section = 38, title = "CH2 EQ", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GtM4_26_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GtM4_26_LoMidF", "GtM4_26_LoMidQ", "GtM4_26_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GtM4_26_HiMidF", "GtM4_26_HiMidQ", "GtM4_26_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GtM4_26_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GtM4_26_Level" } },
				} },
			} },
		} },
		{ section = 39, title = "CH2 Amp Sim", switch = { "IndvOnOff_Hi", 0 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Ch2 Gt Amp Sim", cells = { "GtM4_27_Mode" } },
				} },
			} },
		} },
		{ section = 40, title = "Ch2 N Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch2 N Suppressor", cells = { "GtM4_28_Threshold", "GtM4_28_Release", "GtM4_28_Level" } },
				} },
			} },
		} },
		{ section = 41, title = "CH2 Delay", switch = { "IndvOnOff_Hi", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "GtM4_29_DlyTimeL", "GtM4_29_DlyTimeC", "GtM4_29_DlyTimeR" } },
						{ title = "Level", cells = { "GtM4_29_LevelL", "GtM4_29_LevelC", "GtM4_29_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Ch2 Delay", cells = { "GtM4_29_Feedback", "GtM4_29_LPFilter" } },
				} },
			} },
		} },
		{ section = 42, title = "CH2 Chorus", switch = { "IndvOnOff_Hi", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch2 Chorus", cells = { "GtM4_2A_Mode", "GtM4_2A_Rate", "GtM4_2A_Depth", "GtM4_2A_PreDelay", "GtM4_2A_LPFilter", "GtM4_2A_EffectLevel" } },
				} },
			} },
		} },
		{ section = 43, title = "CH2 Reverb", switch = { "IndvOnOff_Hi", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Ch2 Reverb", cells = { "GtM4_2B_RevTime", "GtM4_2B_PreDelay", "GtM4_2B_HPFilter", "GtM4_2B_LPFilter", "GtM4_2B_DirectLevel", "GtM4_2B_EffectLevel" } },
				} },
			} },
		} },
		{ section = 23, title = "Mixer", density = 0, bands = {
			{ width = 510, columns = {
				{ width = 510, slots = 1, panels = {
					{ kind = "mixer", title = "Channels", columns = { "Pan", "Level" }, rows = {
						{ title = "Ch1", cells = { "GtM4_17_Ch1Pan", "GtM4_17_Ch1Level" } },
						{ title = "Ch2", cells = { "GtM4_17_Ch2Pan", "GtM4_17_Ch2Level" } },
					} },
				} },
			} },
		} },
	},
	[29] = {	-- Bass Multi
		{ section = 8, title = "Slow Gear", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Slow Gear", cells = { "BsM_08_Mode", { "BsM_08_Sens", skip = "BsM_08_Mode_value != 1" }, "BsM_08_Attack", { "BsM_08_Trigger", skip = "BsM_08_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 9, title = "Comp/Limiter", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Comp/Limiter", cells = { "BsM_09_Mode", "BsM_09_Tone", "BsM_09_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "BsM_09_Mode_value != 1 && BsM_09_Mode_value != 0", cells = { { "BsM_09_Sustain", skip = "BsM_09_Mode_value != 1" }, { "BsM_09_Attack", skip = "BsM_09_Mode_value != 1" }, { "BsM_09_Threshold", skip = "BsM_09_Mode_value != 0" }, { "BsM_09_Release", skip = "BsM_09_Mode_value != 0" }, { "BsM_09_Ratio", skip = "BsM_09_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 10, title = "Auto Wah", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Auto Wah", cells = { "BsM_0A_Mode", "BsM_0A_Sens", "BsM_0A_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Modulation", cells = { "BsM_0A_Polarity", "BsM_0A_Manual", "BsM_0A_Peak", "BsM_0A_Rate", "BsM_0A_Depth" } },
				} },
			} },
		} },
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "BsM_0B_Mode", "BsM_0B_Gain", "BsM_0B_Drive", "BsM_0B_Tone", "BsM_0B_DirectLevel", "BsM_0B_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "BsM_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "BsM_0C_LoMidF", "BsM_0C_LoMidQ", "BsM_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "BsM_0C_HiMidF", "BsM_0C_HiMidQ", "BsM_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "BsM_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "BsM_0C_Level" } },
				} },
			} },
		} },
		{ section = 13, title = "Enhancer", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Enhancer", cells = { "BsM_0D_Sens", "BsM_0D_Freq", "BsM_0D_MixLevel", "BsM_0D_LoMixLevel", "BsM_0D_Level" } },
				} },
			} },
		} },
		{ section = 47, title = "Amp Sim", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Bass Amp Sim", cells = { "BsM_2F_Mode" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "BsM_0F_Threshold", "BsM_0F_Release", "BsM_0F_Level" } },
				} },
			} },
		} },
		{ section = 16, title = "Pitch Shift", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Pitch Shifter", cells = { "BsM_10_Mode", "BsM_10_Pitch", "BsM_10_Fine", "BsM_10_PreDelay", "BsM_10_Feedback" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "BsM_10_DirectLevel", "BsM_10_EffectLevel" } },
				} },
			} },
		} },
		{ section = 17, title = "Vibrato", switch = { "IndvOnOff_Hi", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Vibrato", cells = { "BsM_11_Trigger", "BsM_11_Rate", "BsM_11_Depth", "BsM_11_RiseTime" } },
				} },
			} },
		} },
		{ section = 18, title = "Phaser", switch = { "IndvOnOff_Hi", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Phaser", cells = { "BsM_12_Mode", "BsM_12_Rate", "BsM_12_Depth", "BsM_12_Manual", "BsM_12_Resonance", "BsM_12_Step", { "BsM_12_StepRate", skip = "BsM_12_Step_value != 1" } } },
				} },
			} },
		} },
		{ section = 19, title = "Flanger", switch = { "IndvOnOff_Hi", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Modulation", cells = { "BsM_13_Rate", "BsM_13_Depth", "BsM_13_Manual", "BsM_13_Resonance" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Hi", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "BsM_06_DlyTimeL", "BsM_06_DlyTimeC", "BsM_06_DlyTimeR" } },
						{ title = "Level", cells = { "BsM_06_LevelL", "BsM_06_LevelC", "BsM_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "BsM_06_Feedback", "BsM_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Hi", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "BsM_07_Mode", "BsM_07_Rate", "BsM_07_Depth", "BsM_07_PreDelay", "BsM_07_LPFilter", "BsM_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 20, title = "Pan/Trem", switch = { "IndvOnOff_Hi", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Pan/Tremolo", cells = { "BsM_14_Mode", "BsM_14_ModWave", "BsM_14_Rate", "BsM_14_Depth", "BsM_14_Bal" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Hi", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "BsM_03_Mode", "BsM_03_RevTime", "BsM_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "BsM_03_HPFilter", "BsM_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "BsM_03_DirectLevel", "BsM_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[30] = {	-- Vocal Multi
		{ section = 44, title = "Limiter", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Limiter", cells = { "VoM_2C_Threshold", "VoM_2C_Release", "VoM_2C_Ratio", "VoM_2C_Level" } },
				} },
			} },
		} },
		{ section = 45, title = "De-esser", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "De-esser", cells = { "VoM_2D_Sens", "VoM_2D_Freq" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "VoM_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "VoM_0C_LoMidF", "VoM_0C_LoMidQ", "VoM_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "VoM_0C_HiMidF", "VoM_0C_HiMidQ", "VoM_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "VoM_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "VoM_0C_HPFilter", "VoM_0C_LPFilter", "VoM_0C_Level" } },
				} },
			} },
		} },
		{ section = 13, title = "Enhancer", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Enhancer", cells = { "VoM_0D_Sens", "VoM_0D_Freq", "VoM_0D_MixLevel", "VoM_0D_LoMixLevel", "VoM_0D_Level" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "VoM_0F_Threshold", "VoM_0F_Release", "VoM_0F_Level" } },
				} },
			} },
		} },
		{ section = 16, title = "Pitch Shift", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Voices", columns = { "Pre Delay", "Mode", "Pitch", "Fine", "Feedback", "Pan", "Level" }, rows = {
						{ title = "PS1", cells = { "VoM_10_PS1PreDly", "VoM_10_PS1Mode", "VoM_10_PS1Pitch", "VoM_10_PS1Fine", "VoM_10_PS1Feedback", "VoM_10_PS1Pan", "VoM_10_PS1Level" } },
						{ title = "PS2", cells = { "VoM_10_PS2PreDly", "VoM_10_PS2Mode", "VoM_10_PS2Pitch", "VoM_10_PS2Fine", false, "VoM_10_PS2Pan", "VoM_10_PS2Level" } },
						{ title = "PS3", cells = { "VoM_10_PS3PreDly", "VoM_10_PS3Mode", "VoM_10_PS3Pitch", "VoM_10_PS3Fine", false, "VoM_10_PS3Pan", "VoM_10_PS3Level" } },
						{ title = "PS4", cells = { "VoM_10_PS4PreDly", "VoM_10_PS4Mode", "VoM_10_PS4Pitch", "VoM_10_PS4Fine", false, "VoM_10_PS4Pan", "VoM_10_PS4Level" } },
					} },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Output", cells = { "VoM_10_DirectDly", "VoM_10_DirPan", "VoM_10_DirectLevel" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "VoM_06_DlyTimeL", "VoM_06_DlyTimeC", "VoM_06_DlyTimeR" } },
						{ title = "Level", cells = { "VoM_06_LevelL", "VoM_06_LevelC", "VoM_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "VoM_06_Feedback", "VoM_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "VoM_07_Mode", "VoM_07_Rate", "VoM_07_Depth", "VoM_07_PreDelay", "VoM_07_LPFilter", "VoM_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "VoM_03_Mode", "VoM_03_RevTime", "VoM_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "VoM_03_HPFilter", "VoM_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "VoM_03_DirectLevel", "VoM_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[31] = {	-- Guitar Synth
		{ section = 21, title = "Synth", switch = { "IndvOnOff_Lo", 0 }, density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Guitar Synth", cells = { "GSY_15_Sens", "GSY_15_Hold" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Portamento", cells = { "GSY_15_Portament", "GSY_15_PortaTime" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Oscillator", cells = { "GSY_15_Chromatic", "GSY_15_Wave", "GSY_15_OctaveShift", "GSY_15_SOSCP" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 574, slots = 2, panels = {
					{ kind = "controls", title = "Vibrato", cells = { "GSY_15_VibRate", "GSY_15_VibDepth" } },
				} },
				{ width = 856, slots = 3, panels = {
					{ kind = "controls", title = "Output", cells = { "GSY_15_MOSCLevel", "GSY_15_SOSCLevel", "GSY_15_1octMix" } },
				} },
			} },
		} },
		{ section = 256, title = "Filter", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Filter", cells = { "GSY_15_TVFCutoffF", "GSY_15_TVFRes", "GSY_15_TVFDepth" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Envelopes", columns = { "Sens", "Attack", "Decay", "Sustain", "Release" }, rows = {
						{ title = "TVF", cells = { "GSY_15_TVFSens", "GSY_15_TVFAttack", "GSY_15_TVFDecay", "GSY_15_TVFSustain", "GSY_15_TVFRelease" } },
						{ title = "TVA", cells = { "GSY_15_TVASens", "GSY_15_TVAAttack", "GSY_15_TVADecay", "GSY_15_TVASustain", "GSY_15_TVARelease" } },
					} },
				} },
			} },
		} },
		{ section = 22, title = "Synth EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GSY_16_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GSY_16_LoMidF", "GSY_16_LoMidQ", "GSY_16_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GSY_16_HiMidF", "GSY_16_HiMidQ", "GSY_16_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GSY_16_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GSY_16_Level" } },
				} },
			} },
		} },
		{ section = 9, title = "Comp/Limiter", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Comp/Limiter", cells = { "GSY_09_Mode", "GSY_09_Tone", "GSY_09_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "GSY_09_Mode_value != 1 && GSY_09_Mode_value != 0", cells = { { "GSY_09_Sustain", skip = "GSY_09_Mode_value != 1" }, { "GSY_09_Attack", skip = "GSY_09_Mode_value != 1" }, { "GSY_09_Threshold", skip = "GSY_09_Mode_value != 0" }, { "GSY_09_Release", skip = "GSY_09_Mode_value != 0" }, { "GSY_09_Ratio", skip = "GSY_09_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "GSY_0B_Mode", "GSY_0B_Gain", "GSY_0B_Drive", "GSY_0B_Tone", "GSY_0B_Level" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "GSY_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "GSY_0C_LoMidF", "GSY_0C_LoMidQ", "GSY_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "GSY_0C_HiMidF", "GSY_0C_HiMidQ", "GSY_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "GSY_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "GSY_0C_Level" } },
				} },
			} },
		} },
		{ section = 14, title = "Amp Sim", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Guitar Amp Sim", cells = { "GSY_0E_Mode" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "GSY_0F_Threshold", "GSY_0F_Release", "GSY_0F_Level" } },
				} },
			} },
		} },
		{ section = 75, title = "Synth Mixer", density = 0, bands = {
			{ width = 510, columns = {
				{ width = 510, slots = 1, panels = {
					{ kind = "mixer", title = "Channels", columns = { "Pan", "Level" }, rows = {
						{ title = "Synth", cells = { "GSY_4B_SYPan", "GSY_4B_SynthLevel" } },
						{ title = "Guitar", cells = { "GSY_4B_GtPan", "GSY_4B_GuitarLevel" } },
					} },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "GSY_06_DlyTimeL", "GSY_06_DlyTimeC", "GSY_06_DlyTimeR" } },
						{ title = "Level", cells = { "GSY_06_LevelL", "GSY_06_LevelC", "GSY_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "GSY_06_Feedback", "GSY_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "GSY_07_Mode", "GSY_07_Rate", "GSY_07_Depth", "GSY_07_PreDelay", "GSY_07_LPFilter", "GSY_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Hi", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "GSY_03_Mode", "GSY_03_RevTime", "GSY_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "GSY_03_HPFilter", "GSY_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "GSY_03_DirectLevel", "GSY_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[32] = {	-- Bass Synth
		{ section = 76, title = "Synth", switch = { "IndvOnOff_Lo", 0 }, density = 1, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Bass Synth", cells = { "BSY_4C_Sens", "BSY_4C_Hold" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Portamento", cells = { "BSY_4C_Portament", "BSY_4C_PortaTime" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Oscillator", cells = { "BSY_4C_Chromatic", "BSY_4C_Wave", "BSY_4C_OctaveShift", "BSY_4C_SOSCP" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 574, slots = 2, panels = {
					{ kind = "controls", title = "Vibrato", cells = { "BSY_4C_VibRate", "BSY_4C_VibDepth" } },
				} },
				{ width = 856, slots = 3, panels = {
					{ kind = "controls", title = "Output", cells = { "BSY_4C_MOSCLevel", "BSY_4C_SOSCLevel", "BSY_4C_1octMix" } },
				} },
			} },
		} },
		{ section = 256, title = "Filter", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Filter", cells = { "BSY_4C_TVFCutoffF", "BSY_4C_TVFRes", "BSY_4C_TVFDepth" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Envelopes", columns = { "Sens", "Attack", "Decay", "Sustain", "Release" }, rows = {
						{ title = "TVF", cells = { "BSY_4C_TVFSens", "BSY_4C_TVFAttack", "BSY_4C_TVFDecay", "BSY_4C_TVFSustain", "BSY_4C_TVFRelease" } },
						{ title = "TVA", cells = { "BSY_4C_TVASens", "BSY_4C_TVAAttack", "BSY_4C_TVADecay", "BSY_4C_TVASustain", "BSY_4C_TVARelease" } },
					} },
				} },
			} },
		} },
		{ section = 22, title = "Synth EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "BSY_16_LowEQ" } },
						{ title = "Lo-Mid", cells = { "BSY_16_LoMidF", "BSY_16_LoMidQ", "BSY_16_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "BSY_16_HiMidF", "BSY_16_HiMidQ", "BSY_16_HiMidEQ" } },
						{ title = "High", cells = { false, false, "BSY_16_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "BSY_16_Level" } },
				} },
			} },
		} },
		{ section = 9, title = "Comp/Limiter", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Comp/Limiter", cells = { "BSY_09_Mode", "BSY_09_Tone", "BSY_09_Level" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", hidden = "BSY_09_Mode_value != 1 && BSY_09_Mode_value != 0", cells = { { "BSY_09_Sustain", skip = "BSY_09_Mode_value != 1" }, { "BSY_09_Attack", skip = "BSY_09_Mode_value != 1" }, { "BSY_09_Threshold", skip = "BSY_09_Mode_value != 0" }, { "BSY_09_Release", skip = "BSY_09_Mode_value != 0" }, { "BSY_09_Ratio", skip = "BSY_09_Mode_value != 0" } } },
				} },
			} },
		} },
		{ section = 11, title = "OD/Dist", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Overdrive/Dist", cells = { "BSY_0B_Mode", "BSY_0B_Gain", "BSY_0B_Drive", "BSY_0B_Tone", "BSY_0B_DirectLevel", "BSY_0B_EffectLevel" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "BSY_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "BSY_0C_LoMidF", "BSY_0C_LoMidQ", "BSY_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "BSY_0C_HiMidF", "BSY_0C_HiMidQ", "BSY_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "BSY_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "BSY_0C_Level" } },
				} },
			} },
		} },
		{ section = 47, title = "Amp Sim", switch = { "IndvOnOff_Lo", 5 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Bass Amp Sim", cells = { "BSY_2F_Mode" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Suppressor", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Noise Suppressor", cells = { "BSY_0F_Threshold", "BSY_0F_Release", "BSY_0F_Level" } },
				} },
			} },
		} },
		{ section = 75, title = "Synth Mixer", density = 0, bands = {
			{ width = 510, columns = {
				{ width = 510, slots = 1, panels = {
					{ kind = "mixer", title = "Channels", columns = { "Pan", "Level" }, rows = {
						{ title = "Synth", cells = { "BSY_4B_SYPan", "BSY_4B_SynthLevel" } },
						{ title = "Bass", cells = { "BSY_4B_BPan", "BSY_4B_BassLevel" } },
					} },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 6 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "BSY_06_DlyTimeL", "BSY_06_DlyTimeC", "BSY_06_DlyTimeR" } },
						{ title = "Level", cells = { "BSY_06_LevelL", "BSY_06_LevelC", "BSY_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "BSY_06_Feedback", "BSY_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 7 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "BSY_07_Mode", "BSY_07_Rate", "BSY_07_Depth", "BSY_07_PreDelay", "BSY_07_LPFilter", "BSY_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Hi", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "BSY_03_Mode", "BSY_03_RevTime", "BSY_03_PreDelay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "BSY_03_HPFilter", "BSY_03_LPFilter" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "BSY_03_DirectLevel", "BSY_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[33] = {	-- 2ch Mixer
		{ section = 31, title = "CH1 EQ", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Mix2_1F_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Mix2_1F_LoMidF", "Mix2_1F_LoMidQ", "Mix2_1F_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Mix2_1F_HiMidF", "Mix2_1F_HiMidQ", "Mix2_1F_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Mix2_1F_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Mix2_1F_Level" } },
				} },
			} },
		} },
		{ section = 33, title = "Ch1 N Suppressor", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", cells = { "Mix2_21_Threshold", "Mix2_21_Release" } },
				} },
			} },
		} },
		{ section = 71, title = "Mixer", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "mixer", title = "Channels", columns = { "Delay Send", "Chorus Send", "Reverb Send", "Pan", "Level" }, rows = {
						{ title = "Ch1", cells = { "Mix2_47_DelayLevel", "Mix2_47_ChorusLevel", "Mix2_47_ReverbLevel", "Mix2_48_Pan", "Mix2_48_Level" } },
						{ title = "Ch2", cells = { "Mix2_49_DelayLevel", "Mix2_49_ChorusLevel", "Mix2_49_ReverbLevel", "Mix2_4A_Pan", "Mix2_4A_Level" } },
					} },
				} },
			} },
		} },
		{ section = 38, title = "CH2 EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "Mix2_26_LowEQ" } },
						{ title = "Lo-Mid", cells = { "Mix2_26_LoMidF", "Mix2_26_LoMidQ", "Mix2_26_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "Mix2_26_HiMidF", "Mix2_26_HiMidQ", "Mix2_26_HiMidEQ" } },
						{ title = "High", cells = { false, false, "Mix2_26_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "Mix2_26_Level" } },
				} },
			} },
		} },
		{ section = 40, title = "Ch2 N Suppressor", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", cells = { "Mix2_28_Threshold", "Mix2_28_Release" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "Mix2_06_DlyTimeL", "Mix2_06_DlyTimeC", "Mix2_06_DlyTimeR" } },
						{ title = "Level", cells = { "Mix2_06_LevelL", "Mix2_06_LevelC", "Mix2_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "Mix2_06_Feedback", "Mix2_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 3 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "Mix2_07_Mode", "Mix2_07_Rate", "Mix2_07_Depth", "Mix2_07_PreDelay", "Mix2_07_LPFilter", "Mix2_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 4 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "Mix2_03_Mode", "Mix2_03_RevTime", "Mix2_03_PreDelay", "Mix2_03_HPFilter", "Mix2_03_LPFilter", "Mix2_03_EffectLevel" } },
				} },
			} },
		} },
	},
	[34] = {	-- Hum Canceler
		{ section = 52, title = "Hum Canceler", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Hum Canceler", cells = { "HmC_34_Threshold", "HmC_34_Freq" } },
				} },
			} },
		} },
		{ section = 15, title = "Noise Supp", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Dynamics", cells = { "HmC_0F_Threshold", "HmC_0F_Release" } },
				} },
			} },
		} },
	},
	[35] = {	-- Vocal Canceler
		{ section = 53, title = "Vocal Canceler", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "VoC_35_Bal" } },
				} },
			} },
		} },
		{ section = 12, title = "EQ", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Bands", columns = { "Freq", "Q", "Gain" }, rows = {
						{ title = "Low", cells = { false, false, "VoC_0C_LowEQ" } },
						{ title = "Lo-Mid", cells = { "VoC_0C_LoMidF", "VoC_0C_LoMidQ", "VoC_0C_LoMidEQ" } },
						{ title = "Hi-Mid", cells = { "VoC_0C_HiMidF", "VoC_0C_HiMidQ", "VoC_0C_HiMidEQ" } },
						{ title = "High", cells = { false, false, "VoC_0C_HighEQ" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "VoC_0C_Level" } },
				} },
			} },
		} },
		{ section = 54, title = "Key Change", switch = { "IndvOnOff_Lo", 2 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Key Change", cells = { "VoC_36_Mode", "VoC_36_Key", "VoC_36_Fine" } },
				} },
			} },
		} },
	},
	[36] = {	-- Sampler 1
		{ section = 24, title = "Sampler", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Trigger", cells = { "Sm1_18_TriggerLevel", "Sm1_18_TrigMode", "Sm1_18_PreTrig" } },
					{ kind = "controls", title = "Envelope", cells = { "Sm1_18_Attack", "Sm1_18_Decay" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Playback", cells = { "Sm1_18_Pitch", "Sm1_18_Fine", "Sm1_18_PlayMode", "Sm1_18_PlayTime", "Sm1_18_OriginalKey" } },
				} },
			} },
		} },
	},
	[37] = {	-- Sampler 2
		{ section = 24, title = "Sampler", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Trigger", cells = { "Sm2_18_TriggerLevel", "Sm2_18_TrigMode", "Sm2_18_PreTrig" } },
					{ kind = "controls", title = "Envelope", cells = { "Sm2_18_Attack", "Sm2_18_Decay" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Playback", cells = { "Sm2_18_Pitch", "Sm2_18_Fine", "Sm2_18_PlayMode", "Sm2_18_PlayTime", "Sm2_18_OriginalKey" } },
				} },
			} },
		} },
	},
	[38] = {	-- Repeat Play
		{ section = 29, title = "Repeat Play", density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Trigger", cells = { "RpP_1D_TriggerLevel", "RpP_1D_TrigMode" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Envelope", cells = { "RpP_1D_Attack", "RpP_1D_Decay" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 1444, slots = 4, panels = {
					{ kind = "controls", title = "Repeat", cells = { "RpP_1D_ReversePlay", { "RpP_1D_PlayTime", skip = "RpP_1D_TrigMode_value != 1" }, "RpP_1D_Interval", "RpP_1D_RepeatCount" } },
				} },
			} },
			{ width = 1444, columns = {
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Tone", cells = { "RpP_1D_Bass", "RpP_1D_Treble" } },
				} },
				{ width = 715, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "RpP_1D_DirectLevel", "RpP_1D_EffectLevel" } },
				} },
			} },
		} },
	},
	[39] = {	-- Hall + Room
		{ section = 67, title = "Hall", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Hall Reverb", cells = { "HRm_43_RevTime", "HRm_43_PreDelay", "HRm_43_HPFilter", "HRm_43_LPFilter", "HRm_43_EffectLevel" } },
				} },
			} },
		} },
		{ section = 68, title = "Room", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Room Reverb", cells = { "HRm_44_RevTime", "HRm_44_PreDelay", "HRm_44_HPFilter", "HRm_44_LPFilter", "HRm_44_EffectLevel" } },
				} },
			} },
		} },
		{ section = 69, title = "Output", density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "HRm_45_Mode" } },
				} },
			} },
		} },
		{ section = 70, title = "Direct", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "HRm_46_LevelL", "HRm_46_LevelR" } },
				} },
			} },
		} },
	},
	[40] = {	-- Reverb + Delay
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "RvD_03_Mode", "RvD_03_RevTime", "RvD_03_PreDelay", "RvD_03_HPFilter", "RvD_03_LPFilter", "RvD_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "RvD_06_DlyTimeL", "RvD_06_DlyTimeC", "RvD_06_DlyTimeR" } },
						{ title = "Level", cells = { "RvD_06_LevelL", "RvD_06_LevelC", "RvD_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "RvD_06_Feedback", "RvD_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 69, title = "Output", density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "RvD_45_Mode" } },
				} },
			} },
		} },
		{ section = 70, title = "Direct", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "RvD_46_LevelL", "RvD_46_LevelR" } },
				} },
			} },
		} },
	},
	[41] = {	-- Reverb + Chorus
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "RvC_03_Mode", "RvC_03_RevTime", "RvC_03_PreDelay", "RvC_03_HPFilter", "RvC_03_LPFilter", "RvC_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "RvC_07_Mode", "RvC_07_Rate", "RvC_07_Depth", "RvC_07_PreDelay", "RvC_07_LPFilter", "RvC_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 69, title = "Output", density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "RvC_45_Mode" } },
				} },
			} },
		} },
		{ section = 70, title = "Direct", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "RvC_46_LevelL", "RvC_46_LevelR" } },
				} },
			} },
		} },
	},
	[42] = {	-- Reverb + Pitch Shift
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "RvP_03_Mode", "RvP_03_RevTime", "RvP_03_PreDelay", "RvP_03_HPFilter", "RvP_03_LPFilter", "RvP_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 16, title = "Pitch Shift", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 1, panels = {
					{ kind = "grid", title = "Voices", columns = { "Pre Delay", "Mode", "Pitch", "Fine", "Feedback", "Pan", "Level" }, rows = {
						{ title = "PS1", cells = { "RvP_10_PS1PreDly", "RvP_10_PS1Mode", "RvP_10_PS1Pitch", "RvP_10_PS1Fine", "RvP_10_PS1Feedback", "RvP_10_PS1Pan", "RvP_10_PS1Level" } },
						{ title = "PS2", cells = { "RvP_10_PS2PreDly", "RvP_10_PS2Mode", "RvP_10_PS2Pitch", "RvP_10_PS2Fine", false, "RvP_10_PS2Pan", "RvP_10_PS2Level" } },
						{ title = "PS3", cells = { "RvP_10_PS3PreDly", "RvP_10_PS3Mode", "RvP_10_PS3Pitch", "RvP_10_PS3Fine", false, "RvP_10_PS3Pan", "RvP_10_PS3Level" } },
						{ title = "PS4", cells = { "RvP_10_PS4PreDly", "RvP_10_PS4Mode", "RvP_10_PS4Pitch", "RvP_10_PS4Fine", false, "RvP_10_PS4Pan", "RvP_10_PS4Level" } },
					} },
				} },
			} },
		} },
		{ section = 69, title = "Output", density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "RvP_45_Mode" } },
				} },
			} },
		} },
		{ section = 70, title = "Direct", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "RvP_46_LevelL", "RvP_46_LevelR" } },
				} },
			} },
		} },
	},
	[43] = {	-- Reverb + Gate Reverb
		{ section = 3, title = "Reverb", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Reverb", cells = { "RvG_03_Mode", "RvG_03_RevTime", "RvG_03_PreDelay", "RvG_03_HPFilter", "RvG_03_LPFilter", "RvG_03_EffectLevel" } },
				} },
			} },
		} },
		{ section = 4, title = "Gate Reverb", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Gate Reverb", cells = { "RvG_04_GateTime", "RvG_04_PreDelay", "RvG_04_HPFilter", "RvG_04_LPFilter", "RvG_04_EffectLevel" } },
				} },
			} },
		} },
		{ section = 69, title = "Output", density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "RvG_45_Mode" } },
				} },
			} },
		} },
		{ section = 70, title = "Direct", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "RvG_46_LevelL", "RvG_46_LevelR" } },
				} },
			} },
		} },
	},
	[44] = {	-- Delay + Chorus
		{ section = 6, title = "Delay", switch = { "IndvOnOff_Lo", 0 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1046, slots = 1, panels = {
					{ kind = "grid", title = "Taps", columns = { "Left", "Center", "Right" }, rows = {
						{ title = "Delay Time", cells = { "DCh_06_DlyTimeL", "DCh_06_DlyTimeC", "DCh_06_DlyTimeR" } },
						{ title = "Level", cells = { "DCh_06_LevelL", "DCh_06_LevelC", "DCh_06_LevelR" } },
					} },
				} },
				{ width = 384, slots = 1, panels = {
					{ kind = "controls", title = "Delay", cells = { "DCh_06_Feedback", "DCh_06_LPFilter" } },
				} },
			} },
		} },
		{ section = 7, title = "Chorus", switch = { "IndvOnOff_Lo", 1 }, density = 0, bands = {
			{ width = 1444, columns = {
				{ width = 1444, slots = 3, panels = {
					{ kind = "controls", title = "Chorus", cells = { "DCh_07_Mode", "DCh_07_Rate", "DCh_07_Depth", "DCh_07_PreDelay", "DCh_07_LPFilter", "DCh_07_EffectLevel" } },
				} },
			} },
		} },
		{ section = 69, title = "Output", density = 0, bands = {
			{ width = 330, columns = {
				{ width = 330, slots = 1, panels = {
					{ kind = "controls", title = "Output", cells = { "DCh_45_Mode" } },
				} },
			} },
		} },
		{ section = 70, title = "Direct", density = 0, bands = {
			{ width = 650, columns = {
				{ width = 650, slots = 2, panels = {
					{ kind = "controls", title = "Output", cells = { "DCh_46_LevelL", "DCh_46_LevelR" } },
				} },
			} },
		} },
	},
}
