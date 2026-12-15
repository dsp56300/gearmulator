#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <list>
#include <set>
#include <string>
#include <vector>
#include <shared_mutex>

#include "patch.h"
#include "patchdbtypes.h"
#include "search.h"

#include "jobqueue.h"

#include "juce_core/juce_core.h"

namespace pluginLib
{
	enum class ExportType : uint8_t;
	class FileType;
}

namespace pluginLib::patchDB
{
	struct SearchRequest;
	struct Patch;
	struct DataSource;

	class DB
	{
	public:
		using DataSourceLoadedCallback = std::function<void(bool,DataSourceNodePtr)>;

		DB(juce::File _dir);
		virtual ~DB();

		void uiProcess();

		DataSourceNodePtr addDataSource(const DataSource& _ds, const DataSourceLoadedCallback& = [](bool, std::shared_ptr<DataSourceNode>) {});
		void removeDataSource(const DataSource& _ds, bool _save = true);
		void refreshDataSource(const DataSourceNodePtr& _ds);
		void renameDataSource(const DataSourceNodePtr& _ds, const std::string& _newName);
		DataSourceNodePtr getDataSource(const DataSource& _ds);
		std::set<DataSourceNodePtr> getDataSourcesOfSourceType(SourceType _type);

		void getDataSources(std::vector<DataSourceNodePtr>& _dataSources)
		{
			std::shared_lock lock(m_dataSourcesMutex);
			_dataSources.reserve(m_dataSources.size());
			for (const auto& it : m_dataSources)
				_dataSources.push_back(it.second);
		}

		bool setDataSourceMidiBankNumber(const DataSourceNodePtr& _ds, uint32_t _midiBankNumber);
		bool clearDataSourceMidiBankNumber(const DataSourceNodePtr& _ds);
		DataSourceNodePtr getDataSourceByMidiBankNumber(uint32_t _midiBankNumber);

		bool setTagColor(TagType _type, const Tag& _tag, Color _color);
		Color getTagColor(TagType _type, const Tag& _tag) const;
		Color getPatchColor(const PatchPtr& _patch, const TypedTags& _tagsToIgnore) const;

		bool addTag(TagType _type, const Tag& _tag);
		bool removeTag(TagType _type, const Tag& _tag);

		void getTags(TagType _type, std::set<Tag>& _tags);
		bool modifyTags(const std::vector<PatchPtr>& _patches, const TypedTags& _tags);
		// Virtual so a device can follow up on a rename, e.g. push the new name to
		// the hardware when the renamed patch is the one currently loaded.
		virtual bool renamePatch(const PatchPtr& _patch, const std::string& _name);
		bool replacePatch(const PatchPtr& _existing, const PatchPtr& _new);

		SearchHandle search(SearchRequest&& _request);
		SearchHandle search(SearchRequest&& _request, SearchCallback&& _callback);
		SearchHandle findDatasourceForPatch(const PatchPtr& _patch, SearchCallback&& _callback);

		void cancelSearch(uint32_t _handle);
		std::shared_ptr<Search> getSearch(SearchHandle _handle);
		std::shared_ptr<Search> getSearch(const DataSource& _dataSource);

		void copyPatchesTo(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches, int _insertRow = -1,
		                   const std::function<void(const std::vector<PatchPtr>&)>& _successCallback = {});
		void removePatches(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches);
		bool movePatchesTo(uint32_t _position, const std::vector<PatchPtr>& _patches);

		static bool isValid(const PatchPtr& _patch);

		PatchPtr requestPatchForPart(uint32_t _part, uint64_t _userData = 0);
		virtual bool requestPatchForPart(Data& _data, uint32_t _part, uint64_t _userData) = 0;

		bool isLoading() const { return m_loading; }
		bool isScanning() const { return !m_loader.empty(); }

		bool writePatchesToFile(const juce::File& _file, const std::vector<PatchPtr>& _patches);

		static void assign(const PatchPtr& _patch, const PatchModificationsPtr& _mods);

		// The modifications saved for a patch: tags, favourites, a rename. They are keyed by data source, program and
		// patch hash, but a product that did not hash its patches saved them under an all-zero hash, which stops
		// matching once it does. Data source and program alone identified the patch then, so such an entry is still
		// found that way. A product that always hashed never saved one, and an entry with the real hash wins.
		static std::map<PatchKey, PatchModificationsPtr>::iterator findModifications(
			std::map<PatchKey, PatchModificationsPtr>& _modifications, const Patch& _patch);

		static std::string createValidFilename(const std::string& _name);

	protected:
		DataSourceNodePtr addDataSource(const DataSource& _ds, bool _save, const DataSourceLoadedCallback& = [](bool , std::shared_ptr<DataSourceNode>) {});

	public:
		virtual bool loadData(DataList& _results, const DataSourceNodePtr& _ds);
		virtual bool loadData(DataList& _results, const DataSource& _ds);

		// a product with ROM data sources returns their patches
		virtual bool loadRomData(DataList& _results, uint32_t _bank, uint32_t _program) { return false; }

		// Version stamp of everything loadRomData produces. The cache stores ROM
		// data sources WITH their decoded patches; without this, a decoder fix
		// keeps serving the old conversions from cache forever. Bump the value a
		// plugin returns whenever its ROM-decoded output changes - on mismatch
		// only SourceType::Rom entries are dropped from the restored cache (and
		// rescanned), user data and tags survive.
		virtual uint32_t getRomDataVersion() const { return 0; }
		virtual bool loadFile(DataList& _results, const std::string& _file);
		virtual bool loadLocalStorage(DataList& _results, const DataSource& _ds);
		virtual bool loadFolder(const DataSourceNodePtr& _folder);
		virtual PatchPtr initializePatch(Data&& _sysex, const std::string& _defaultPatchName) = 0;
		// initializePatch() plus the check that it set Patch::hash, which patch modifications, duplicate detection and
		// search by content all rely on. The DB and the patch manager create every patch through this.
		PatchPtr createPatch(Data&& _sysex, const std::string& _defaultPatchName);
		virtual Data applyModifications(const PatchPtr& _patch, const FileType& _fileType, ExportType _exportType) const = 0;
		virtual bool parseFileData(DataList& _results, const Data& _data, const std::string& _filename);
		virtual bool equals(const PatchPtr& _a, const PatchPtr& _b) const
		{
			return _a == _b || _a->hash == _b->hash;
		}
		virtual void processDirty(const Dirty& _dirty) = 0;

	protected:
		DataList getMidiMessages(const DataSourceNodePtr& _source) const;
		DataList getMidiMessages(const PatchPtr& _patch) const;

		virtual void onLoadFinished() {}

		virtual void startLoaderThread(const juce::File& _migrateFromDir = {});
		void stopLoaderThread();

		void runOnLoaderThread(std::function<void()>&& _func);
		void runOnUiThread(const std::function<void()>& _func);

	private:
		void addDataSource(const DataSourceNodePtr& _ds);
		void removeDataSourceNow(const DataSource& _ds);
		// the patches that the files of a data source hold, they are not added to it
		std::vector<PatchPtr> createPatches(const DataSourceNodePtr& _ds);
		// createPatches() with the modifications from the json of the data source
		std::vector<PatchPtr> readPatches(const DataSourceNodePtr& _ds);
		void replacePatches(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches);

		bool appendMidiMessages(DataList& _messages, const PatchPtr& _patch) const;
		void indexPatches(const std::vector<PatchPtr>& _patches); // caller holds m_patchesMutex
		bool removePatch(const PatchPtr& _patch);

		bool internalAddTag(TagType _type, const Tag& _tag);
		bool internalRemoveTag(TagType _type, const Tag& _tag);

		bool executeSearch(Search& _search);
		// whether _patch is a match for a search by the content of _requestPatch
		bool matchesPatchContent(const PatchPtr& _requestPatch, const PatchPtr& _patch) const;
		void updateSearches(const std::vector<PatchPtr>& _patches);
		bool removePatchesFromSearches(const std::vector<PatchPtr>& _keys);

		void preservePatchModifications(const PatchPtr& _patch);
		void preservePatchModifications(const std::vector<PatchPtr>& _patches);

		Color getTagColorInternal(TagType _type, const Tag& _tag) const;

		bool loadJson();
		bool loadPatchModifications(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches);
		bool readPatchModifications(std::map<PatchKey, PatchModificationsPtr>& _patchModifications, juce::var& _json, const DataSourceNodePtr& _ds) const;
		static bool loadPatchModifications(std::map<PatchKey, PatchModificationsPtr>& _patchModifications, const juce::var& _parentNode, const DataSourceNodePtr& _dataSource = nullptr);

		bool deleteFile(const juce::File& _file);

		// Writes what changed, merged with what other instances of the plugin wrote since this one last read or wrote
		// the files, and takes over what they changed (BUG-10626). Runs on the loader thread
		bool saveJson();
		bool saveJson(const juce::File& _target, juce::DynamicObject* _src);

		// A json file as its leaves: the path of each one and its value as json text. An array element is a leaf too,
		// the patch manager keeps no order in its arrays
		using FlatJson = std::map<std::string, std::string>;

		juce::var createJson(const std::set<DataSourceNodePtr>& _modificationsInGlobalJson);
		juce::var createJson(const DataSourceNodePtr& _ds);
		void applyJson(const juce::var& _ours, const juce::var& _merged);
		void applyPatchModifications(const juce::var& _ours, const juce::var& _merged, const DataSourceNodePtr& _ds);
		void syncFileJson(const DataSourceNodePtr& _ds, bool _othersWrote, bool& _wrote, std::set<DataSourceNodePtr>& _modificationsInGlobalJson);
		void syncUserBank(const DataSourceNodePtr& _ds, bool _othersWrote, bool& _wrote);
		bool writeUserBank(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches);
		std::vector<std::string> getUserBankEntries(const std::vector<PatchPtr>& _patches) const;
		void markSearchesDirty(const std::vector<PatchPtr>& _patches);
		void pollFiles();

	public:
		juce::File getJsonFile(const DataSource& _ds) const;
		juce::File getLocalStorageFile(const DataSource& _ds) const;

	private:
		void pushError(std::string _string);

		juce::File getTempFile(const juce::File& _target) const;
		static bool moveFileWithRetry(const juce::File& _src, const juce::File& _dst);

		bool loadCache();
		void saveCache();
		juce::File getCacheFile() const;
		juce::File getJsonFile() const;
		juce::File getLockFile() const;

		// IO
		const juce::File m_settingsDir;

		// loader
		JobQueue m_loader;
		// stopping the loader drops the jobs queued behind its stop, the data is complete only if every job ran
		std::atomic<uint32_t> m_loaderJobsQueued{0};
		std::atomic<uint32_t> m_loaderJobsDone{0};

		// ui
		std::mutex m_uiMutex;
		std::list<std::function<void()>> m_uiFuncs;
		Dirty m_dirty;

		// data
		std::shared_mutex m_dataSourcesMutex;
		std::map<DataSource, DataSourceNodePtr> m_dataSources;	// we need a key to find duplicates, but at the same time we need pointers to do the parent relation

		mutable std::shared_mutex m_patchesMutex;
		std::unordered_map<TagType, std::set<Tag>> m_tags;
		std::unordered_map<TagType, std::unordered_map<Tag, uint32_t>> m_tagColors;
		std::map<PatchKey, PatchModificationsPtr> m_patchModifications;

		// search
		std::shared_mutex m_searchesMutex;
		std::unordered_map<uint32_t, std::shared_ptr<Search>> m_searches;
		std::unordered_set<SearchHandle> m_cancelledSearches;
		uint32_t m_nextSearchHandle = 0;

		// state
		bool m_loading = true;
		bool m_cacheDirty = false;
		// getRomDataVersion() captured in startLoaderThread(), while the derived
		// class is alive; ~DB() cannot dispatch the virtual any more.
		uint32_t m_romDataVersion = 0;

		// MIDI bank assignments waiting for their datasource, by datasource and its ROM: from the JSON, and those of ROM
		// banks that went away, the banks of another ROM for example. Applied when the datasource is added
		using MidiBankKey = std::pair<DataSource, std::string>;
		std::map<MidiBankKey, uint32_t> m_pendingMidiBankAssignments;

		// The files as this instance last read or wrote them, the base of the merge in saveJson(). Loader thread only
		std::string m_jsonText;
		FlatJson m_jsonBase;
		std::map<std::string, FlatJson> m_fileJsonBases;					// the json of each file data source, by its path
		std::map<std::string, std::vector<std::string>> m_userBankBases;	// each user bank by its file, see getUserBankEntries()
		std::set<std::string> m_unwritableJsonFiles;						// of file data sources, their modifications go into the global json
		std::set<DataSource> m_queuedDataSources;							// from the json, not loaded yet

		// a look at the global json for writes of other instances, on the UI thread
		uint32_t m_lastPollMs = 0;
		juce::int64 m_polledJsonTime = 0;
		juce::int64 m_polledJsonSize = -1;
		std::atomic<bool> m_syncQueued{false};
	};
}
