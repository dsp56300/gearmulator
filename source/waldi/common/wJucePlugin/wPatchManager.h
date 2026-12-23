#pragma once

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

namespace jucePluginEditorLib
{
	class Processor;
}

namespace wJucePlugin
{
	class Controller;

	// What the patch managers of the Waldorf products share: a Multi, and an Arrangement, which is a Multi followed by the
	// sound of every part. Both carry the name of the Multi, and loading one switches the device to Multi mode
	class PatchManager : public jucePluginEditorLib::patchManager::PatchManager
	{
	public:
		enum class PatchType
		{
			Invalid,
			Single,
			Multi,
			Drum,
			Arrangement
		};

		// user data of a save request for an Arrangement
		static constexpr uint64_t g_userDataArrangement = 2;

		PatchManager(jucePluginEditorLib::Processor& _processor, Controller& _controller, size_t _multiNameOffset);

		PatchType detectPatchType(const pluginLib::patchDB::Data& _sysex) const;

		std::string verifyDropOntoPart(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) const override;

	protected:
		enum class DumpType
		{
			Invalid,
			Single,
			Multi,
			Drum
		};

		// a single and the dump that belongs to it, empty if there is none
		struct Sound
		{
			pluginLib::patchDB::Data single;
			pluginLib::patchDB::Data attached;
		};

		virtual DumpType getDumpType(const pluginLib::patchDB::Data& _dump) const = 0;
		// a single that belongs to the sound before it and is saved and loaded with it
		virtual bool isAttachedToSound(const pluginLib::patchDB::Data&) const { return false; }
		// the last step before a dump of a patch is saved or sent, the checksum at least
		virtual void finishDump(pluginLib::patchDB::Data& _dump, DumpType _type) const = 0;
		// the sound of a part in Multi mode
		virtual pluginLib::patchDB::Data createPartSound(uint8_t _part) const = 0;
		virtual void activateSound(Sound& _sound, uint8_t _part) = 0;

		// the sounds from _first on, false if anything else is in between
		bool getSounds(std::vector<Sound>& _sounds, const synthLib::SysexBufferList& _msgs, size_t _first) const;
		bool getSounds(std::vector<Sound>& _sounds, const pluginLib::patchDB::Data& _sysex, size_t _first) const;

		// A Multi followed by the sounds of all parts becomes one Arrangement, a sound becomes one entry with the dump that
		// belongs to it
		void mergeArrangements(pluginLib::patchDB::DataList& _results) const;

		// the device's Multi with the sounds of all parts
		bool requestArrangement(pluginLib::patchDB::Data& _data) const;

		pluginLib::patchDB::PatchPtr initializeMultiPatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName, PatchType _type) const;
		// a Multi or an Arrangement with the patch's name in the Multi
		pluginLib::patchDB::Data applyMultiModifications(const pluginLib::patchDB::PatchPtr& _patch, PatchType _type) const;

		bool activateMulti(const pluginLib::patchDB::Data& _multi);
		bool activateArrangement(const pluginLib::patchDB::Data& _arrangement);

		static std::string extractName(const pluginLib::patchDB::Data& _sysex, size_t _offset, size_t _length);
		// the patch's name, if it has one, into the name field of a dump
		static void writeName(pluginLib::patchDB::Data& _dump, size_t _offset, size_t _length, const std::string& _name);

	private:
		bool isDump(const pluginLib::patchDB::Data& _dump, DumpType _type) const;

		Controller& m_controller;
		const size_t m_multiNameOffset;
	};
}
