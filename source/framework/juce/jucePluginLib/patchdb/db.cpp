#include "db.h"

#include <algorithm>
#include <cassert>
#include <limits>

#include "../filetype.h"
#include "datasource.h"
#include "patch.h"
#include "patchmodifications.h"

#include "synthLib/midiToSysex.h"

#include "baseLib/hybridcontainer.h"
#include "baseLib/binarystream.h"
#include "baseLib/fileLock.h"
#include "baseLib/filesystem.h"
#include "baseLib/md5.h"

#include "dsp56kBase/logging.h"

#include <thread>

namespace pluginLib::patchDB
{
	constexpr const char* g_fileNameCache = "patchmanagerdb.cache";
	constexpr const char* g_filenameJson  = "patchmanagerdb.json";
	constexpr const char* g_filenameLock  = "patchmanagerdb.lock";

	static constexpr bool g_cacheEnabled = true;

	// how long an instance waits for another one to finish its saveJson()
	static constexpr uint32_t g_lockTimeoutMs = 5000;

	namespace
	{
		// the key of a datasource's MIDI bank assignment: its identity, without its patches, and its ROM
		std::pair<DataSource, std::string> midiBankKey(const DataSource& _ds)
		{
			DataSource key;
			key.type = _ds.type;
			key.name = _ds.name;
			key.bank = _ds.bank;
			return {key, _ds.romName};
		}

		// The leaves of a json, see DB::FlatJson. Separators that json text never contains, it escapes control characters
		constexpr char g_pathSeparator = '\x1f';
		constexpr char g_elementMarker = '\x1e';

		void flatten(std::map<std::string, std::string>& _flat, const juce::var& _var, const std::string& _path)
		{
			if (const auto* obj = _var.getDynamicObject())
			{
				for (const auto& p : obj->getProperties())
					flatten(_flat, p.value, _path + g_pathSeparator + p.name.toString().toStdString());
			}
			else if (const auto* arr = _var.getArray())
			{
				for (const auto& e : *arr)
					_flat[_path + g_pathSeparator + g_elementMarker + juce::JSON::toString(e, true).toStdString()];
			}
			else if (!_var.isVoid() && !_var.isUndefined())
			{
				_flat[_path] = juce::JSON::toString(_var, true).toStdString();
			}
		}

		std::map<std::string, std::string> flattenJson(const juce::var& _json)
		{
			std::map<std::string, std::string> flat;
			flatten(flat, _json, {});
			// a new one with every write, see DB::saveJson()
			flat.erase(std::string(1, g_pathSeparator) + "revision");
			return flat;
		}

		juce::var unflattenJson(const std::map<std::string, std::string>& _flat)
		{
			juce::var root(new juce::DynamicObject());

			for (const auto& [path, value] : _flat)
			{
				std::vector<std::string> parts;
				for (size_t start = 1;;)
				{
					const auto end = path.find(g_pathSeparator, start);
					parts.push_back(path.substr(start, end == std::string::npos ? std::string::npos : end - start));
					if (end == std::string::npos)
						break;
					start = end + 1;
				}

				if (std::any_of(parts.begin(), parts.end(), [](const std::string& _p) { return _p.empty(); }))
					continue;

				const auto isElement = parts.back().front() == g_elementMarker;

				if (isElement && parts.size() < 2)
					continue;

				auto* obj = root.getDynamicObject();

				for (size_t i = 0; i < parts.size() - (isElement ? 2 : 1); ++i)
				{
					const juce::Identifier id{juce::String(parts[i])};
					if (!obj->getProperty(id).getDynamicObject())
						obj->setProperty(id, new juce::DynamicObject());
					obj = obj->getProperty(id).getDynamicObject();
				}

				if (isElement)
				{
					const juce::Identifier id{juce::String(parts[parts.size() - 2])};
					if (!obj->getProperty(id).isArray())
						obj->setProperty(id, juce::Array<juce::var>());
					obj->getProperty(id).getArray()->add(juce::JSON::fromString(parts.back().substr(1)));
				}
				else
				{
					obj->setProperty(juce::Identifier(juce::String(parts.back())), juce::JSON::fromString(value));
				}
			}

			return root;
		}

		// what this instance changed since the base wins, everything else is what the file holds now
		std::map<std::string, std::string> merge(const std::map<std::string, std::string>& _base, const std::map<std::string, std::string>& _ours, const std::map<std::string, std::string>& _theirs)
		{
			auto result = _theirs;

			const auto take = [&](const std::string& _key)
			{
				const auto b = _base.find(_key);
				const auto o = _ours.find(_key);
				const auto inBase = b != _base.end();
				const auto inOurs = o != _ours.end();

				if (inBase == inOurs && (!inBase || b->second == o->second))
					return;

				if (inOurs)
					result[_key] = o->second;
				else
					result.erase(_key);
			};

			for (const auto& [key, _] : _base)
				take(key);
			for (const auto& [key, _] : _ours)
				take(key);

			return result;
		}

		std::string toCanonicalString(const juce::var& _json)
		{
			std::string result;
			for (const auto& [path, value] : flattenJson(_json))
				result += path + '=' + value + '\n';
			return result;
		}

		std::set<std::string> getElements(const juce::var& _array)
		{
			std::set<std::string> result;
			if (const auto* a = _array.getArray())
			{
				for (const auto& e : *a)
					result.insert(juce::JSON::toString(e, true).toStdString());
			}
			return result;
		}

		std::set<std::string> getPropertyNames(const juce::var& _a, const juce::var& _b)
		{
			std::set<std::string> result;
			for (const auto* v : {&_a, &_b})
			{
				if (const auto* o = v->getDynamicObject())
				{
					for (const auto& p : o->getProperties())
						result.insert(p.name.toString().toStdString());
				}
			}
			return result;
		}

		// the json that a cache goes with, see DB::loadCache()
		std::string getJsonStamp(const std::string& _jsonText)
		{
			if (_jsonText.empty())
				return {};
			return baseLib::MD5(reinterpret_cast<const uint8_t*>(_jsonText.data()), static_cast<uint32_t>(_jsonText.size())).toString();
		}
	}

	DB::DB(juce::File _dir)
	: m_settingsDir(std::move(_dir))
	, m_loader("PatchLoader", false, dsp56k::ThreadPriority::Lowest)
	{
		m_settingsDir.createDirectory();
	}

	DB::~DB()
	{
		assert(m_loader.destroyed() && "stopLoaderThread() needs to be called by derived class in destructor, a patch manager calls it in shutdown()");

		stopLoaderThread();

		// Only data that is complete goes into the cache. Stopping the loader drops the jobs queued behind its stop, such
		// as the data sources a load from the json queued: a cache saved then lacks them, and the next start would take
		// it as complete (BUG-10481). The loader is stopped already, so it is empty either way
		const bool complete = m_loaderJobsDone == m_loaderJobsQueued;

		if(complete && m_cacheDirty && g_cacheEnabled)
			saveCache();
	}

	DataSourceNodePtr DB::addDataSource(const DataSource& _ds, const DataSourceLoadedCallback& _callback)
	{
		return addDataSource(_ds, true, _callback);
	}

	// Snapshot complete hardware messages while the patches and their program numbers are stable.
	DataList DB::getMidiMessages(const DataSourceNodePtr& _source) const
	{
		if (!_source)
			return {};

		std::shared_lock lock(m_patchesMutex);
		std::vector<PatchPtr> sorted(_source->patches.begin(), _source->patches.end());
		DataSource::sortByProgram(sorted);

		DataList messages;
		for (const auto& patch : sorted)
		{
			if (!appendMidiMessages(messages, patch))
				return {};
		}
		return messages;
	}

	DataList DB::getMidiMessages(const PatchPtr& _patch) const
	{
		std::shared_lock lock(m_patchesMutex);
		DataList messages;
		if (!appendMidiMessages(messages, _patch))
			return {};
		return messages;
	}

	bool DB::appendMidiMessages(DataList& _messages, const PatchPtr& _patch) const
	{
		if (!_patch)
			return false;
		const auto data = applyModifications(_patch, FileType::Syx, ExportType::File);
		const auto first = _messages.size();
		synthLib::MidiToSysex::splitMultipleSysex(_messages, data);
		size_t bytes = 0;
		for (auto i = first; i < _messages.size(); ++i)
			bytes += _messages[i].size();
		return bytes && bytes == data.size();
	}

	bool DB::writePatchesToFile(const juce::File& _file, const std::vector<PatchPtr>& _patches)
	{
		std::vector<uint8_t> sysexBuffer;
		sysexBuffer.reserve(_patches.front()->sysex.size() * _patches.size());

		for (const auto& patch : _patches)
		{
			const auto patchSysex = patch->sysex;

			if(!patchSysex.empty())
				sysexBuffer.insert(sysexBuffer.end(), patchSysex.begin(), patchSysex.end());
		}

		const auto tempFile = getTempFile(_file);

		if(!tempFile.replaceWithData(sysexBuffer.data(), sysexBuffer.size()))
		{
			pushError("Failed to write to file " + tempFile.getFullPathName().toStdString() + ", make sure that it is not write protected");
			return false;
		}
		if(!moveFileWithRetry(tempFile, _file))
		{
			pushError("Failed to move " + tempFile.getFullPathName().toStdString() + " to " + _file.getFullPathName().toStdString());
			deleteFile(tempFile);
			return false;
		}
		return true;
	}

	void DB::assign(const PatchPtr& _patch, const PatchModificationsPtr& _mods)
	{
		if(!_patch || !_mods)
			return;

		_patch->modifications = _mods;
		_mods->patch = _patch;
		_mods->updateCache();
	}

	std::string DB::createValidFilename(const std::string& _name)
	{
		std::string result;
		result.reserve(_name.size());

		for (const char c : _name)
		{
			if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
				result += c;
			else
				result += '_';
		}
		return result;
	}

	DataSourceNodePtr DB::addDataSource(const DataSource& _ds, const bool _save, const DataSourceLoadedCallback& _callback)
	{
		const auto needsSave = _save && _ds.origin == DataSourceOrigin::Manual && _ds.type != SourceType::Rom;

		auto ds = std::make_shared<DataSourceNode>(_ds);

		runOnLoaderThread([this, ds, needsSave, _callback]
		{
			addDataSource(ds);

			runOnUiThread([ds, _callback]
			{
				_callback(true, ds);
			});

			if(needsSave)
				saveJson();
		});

		return ds;
	}

	void DB::removeDataSource(const DataSource& _ds, bool _save/* = true*/)
	{
		runOnLoaderThread([this, _ds, _save]
		{
			removeDataSourceNow(_ds);

			if(_save)
				saveJson();
		});
	}

	void DB::removeDataSourceNow(const DataSource& _ds)
	{
		std::unique_lock lockDs(m_dataSourcesMutex);

		const auto it = m_dataSources.find(_ds);
		if (it == m_dataSources.end())
			return;
		m_cacheDirty = true;

		const auto ds = it->second;

		// if a DS is removed that is of type Manual, and it has a parent, switch it to Autogenerated but don't remove it
		if (ds->origin == DataSourceOrigin::Manual && ds->hasParent())
		{
			ds->origin = DataSourceOrigin::Autogenerated;

			std::unique_lock lockUi(m_uiMutex);
			m_dirty.dataSources = true;
			return;
		}

		std::set<DataSourceNodePtr> removedDataSources{it->second};
		std::vector<PatchPtr> removedPatches;

		// remove all datasources that are a child of the one being removed
		std::function<void(const DataSourceNodePtr&)> removeChildren = [&](const DataSourceNodePtr& _parent)
		{
			for (auto& child : _parent->getChildren())
			{
				const auto c = child.lock();

				if (!c || c->origin == DataSourceOrigin::Manual)
					continue;

				removedDataSources.insert(c);
				removeChildren(c);
			}
		};

		removeChildren(ds);

		for (const auto& removed : removedDataSources)
		{
			removedPatches.insert(removedPatches.end(), removed->patches.begin(), removed->patches.end());
			m_dataSources.erase(*removed);

			// the plugin registers a ROM bank again when its ROM is loaded again, it gets its MIDI bank back then
			if (removed->type == SourceType::Rom && removed->midiBankNumber != g_invalidMidiBankNumber)
				m_pendingMidiBankAssignments[midiBankKey(*removed)] = removed->midiBankNumber;
		}

		lockDs.unlock();

		const auto patchesChanged = !removedPatches.empty();

		removePatchesFromSearches(removedPatches);

		{
			std::unique_lock pl(m_patchesMutex);
			preservePatchModifications(removedPatches);
			for (const auto& source : removedDataSources)
				source->patches.clear();
		}

		{
			std::unique_lock lockUi(m_uiMutex);

			m_dirty.dataSources = true;
			if (patchesChanged)
				m_dirty.patches = true;
		}

		for (auto& removedDataSource : removedDataSources)
		{
			removedDataSource->setParent(nullptr);
			removedDataSource->removeAllChildren();
		}
	}

	void DB::refreshDataSource(const DataSourceNodePtr& _ds)
	{
		auto parent = _ds->getParent();

		removeDataSource(*_ds, false);

		runOnLoaderThread([this, parent, _ds]
		{
			_ds->setParent(parent);
			addDataSource(_ds);
			saveJson();
		});
	}

	void DB::renameDataSource(const DataSourceNodePtr& _ds, const std::string& _newName)
	{
		if(_ds->type != SourceType::LocalStorage)
			return;

		if(_newName.empty())
			return;

		runOnLoaderThread([this, _ds, _newName]
		{
			juce::File oldFile;
			juce::File oldJsonFile;

			{
				std::unique_lock lockDs(m_dataSourcesMutex);
				const auto it = m_dataSources.find(*_ds);

				if(it == m_dataSources.end())
					return;

				const auto ds = it->second;

				if(ds->name == _newName)
					return;

				for (const auto& [_, d] : m_dataSources)
				{
					if(d->type == SourceType::LocalStorage && d->name == _newName)
						return;
				}

				oldFile = getLocalStorageFile(*ds);
				oldJsonFile = getJsonFile(*ds);

				ds->name = _newName;

				m_dataSources.erase(it);
				m_dataSources.insert({*ds, ds});
			}

			std::unique_lock lockUi(m_uiMutex);
			m_dirty.dataSources = true;

			saveJson();

			deleteFile(oldFile);
			deleteFile(oldJsonFile);
		});
	}

	DataSourceNodePtr DB::getDataSource(const DataSource& _ds)
	{
		std::shared_lock lock(m_dataSourcesMutex);
		const auto it = m_dataSources.find(_ds);
		if(it == m_dataSources.end())
			return {};
		return it->second;
	}

	std::set<DataSourceNodePtr> DB::getDataSourcesOfSourceType(const SourceType _type)
	{
		std::set<DataSourceNodePtr> results;

		{
			std::shared_lock lockDS(m_dataSourcesMutex);
			for (const auto& ds : m_dataSources)
			{
				if(ds.second->type == _type)
					results.insert(ds.second);
			}
		}

		return results;
	}

	bool DB::setDataSourceMidiBankNumber(const DataSourceNodePtr& _ds, const uint32_t _midiBankNumber)
	{
		if (_midiBankNumber >= g_midiBankNumberCount)
			return false;

		{
			std::unique_lock lock(m_dataSourcesMutex);

			// check for duplicates
			for (const auto& it : m_dataSources)
			{
				if (it.second != _ds && it.second->midiBankNumber == _midiBankNumber)
					return false;
			}

			_ds->midiBankNumber = _midiBankNumber;
		}

		{
			std::scoped_lock lock(m_uiMutex);
			m_dirty.dataSources = true;
		}
		runOnLoaderThread([this]{ saveJson(); });
		return true;
	}

	bool DB::clearDataSourceMidiBankNumber(const DataSourceNodePtr& _ds)
	{
		{
			std::unique_lock lock(m_dataSourcesMutex);
			_ds->midiBankNumber = g_invalidMidiBankNumber;
		}

		{
			std::scoped_lock lock(m_uiMutex);
			m_dirty.dataSources = true;
		}
		runOnLoaderThread([this]{ saveJson(); });
		return true;
	}

	DataSourceNodePtr DB::getDataSourceByMidiBankNumber(const uint32_t _midiBankNumber)
	{
		std::shared_lock lock(m_dataSourcesMutex);
		for (const auto& it : m_dataSources)
		{
			if (it.second->midiBankNumber == _midiBankNumber)
				return it.second;
		}
		return {};
	}

	bool DB::setTagColor(const TagType _type, const Tag& _tag, const Color _color)
	{
		std::unique_lock lock(m_patchesMutex);
		if(_color == g_invalidColor)
		{
			const auto itType = m_tagColors.find(_type);

			if(itType == m_tagColors.end())
				return false;

			if(!itType->second.erase(_tag))
				return false;
		}
		else
		{
			if(m_tagColors[_type][_tag] == _color)
				return false;
			m_tagColors[_type][_tag] = _color;
		}

		std::unique_lock lockUi(m_uiMutex);
		m_dirty.tags.insert(_type);

		// TODO: this might spam saving if this function is called too often
		runOnLoaderThread([this]
		{
			saveJson();
		});
		return true;
	}

	Color DB::getTagColor(const TagType _type, const Tag& _tag) const
	{
		std::shared_lock lock(m_patchesMutex);
		return getTagColorInternal(_type, _tag);
	}

	Color DB::getPatchColor(const PatchPtr& _patch, const TypedTags& _tagsToIgnore) const
	{
		const auto& tags = _patch->getTags();

		for (const auto& itType : tags.get())
		{
			for (const auto& tag : itType.second.getAdded())
			{
				if(_tagsToIgnore.containsAdded(itType.first, tag))
					continue;

				const auto c = getTagColor(itType.first, tag);
				if(c != g_invalidColor)
					return c;
			}
		}

		return g_invalidColor;
	}

	bool DB::addTag(const TagType _type, const std::string& _tag)
	{
		{
			std::unique_lock lock(m_patchesMutex);
			if (!internalAddTag(_type, _tag))
				return false;
		}
		runOnLoaderThread([this]
		{
			saveJson();
		});
		return true;
	}

	bool DB::removeTag(TagType _type, const Tag& _tag)
	{
		{
			std::unique_lock lock(m_patchesMutex);
			if (!internalRemoveTag(_type, _tag))
				return false;
		}
		runOnLoaderThread([this]
		{
			saveJson();
		});
		return true;
	}

	void DB::uiProcess()
	{
		std::list<std::function<void()>> uiFuncs;

		Dirty dirty;
		{
			std::scoped_lock lock(m_uiMutex);
			std::swap(uiFuncs, m_uiFuncs);
			std::swap(dirty, m_dirty);
		}

		processDirty(dirty);

		for (const auto& func : uiFuncs)
			func();

		// Loaded once every job queued for the loader ran, the running one included (pending() missed it), and not
		// before startLoaderThread(): the timer runs from the construction on, in a Linux plugin on a message thread of
		// its own, while the product's patch manager constructor still boots the device (BUG-10514). Done is read
		// first, a job queues the jobs it adds before it counts as done
		const auto done = m_loaderJobsDone.load();
		if(isLoading() && done && done == m_loaderJobsQueued.load())
		{
			m_loading = false;
			onLoadFinished();
		}

		pollFiles();
	}

	void DB::pollFiles()
	{
		// Other instances of the plugin write the same files, and each write changes the global json. A look at its
		// time and size once a second finds the writes of the others, saveJson() takes over what they changed. Not
		// while loading: the json is not loaded yet
		if(isLoading())
			return;

		const auto now = juce::Time::getMillisecondCounter();
		if(now - m_lastPollMs < 1000)
			return;
		m_lastPollMs = now;

		const auto file = getJsonFile();
		const auto time = file.getLastModificationTime().toMilliseconds();
		const auto size = file.getSize();

		if(time == m_polledJsonTime && size == m_polledJsonSize)
			return;

		m_polledJsonTime = time;
		m_polledJsonSize = size;

		if(m_syncQueued.exchange(true))
			return;

		runOnLoaderThread([this]
		{
			m_syncQueued = false;
			saveJson();
		});
	}

	uint32_t DB::search(SearchRequest&& _request, SearchCallback&& _callback)
	{
		const auto handle = m_nextSearchHandle++;

		auto s = std::make_shared<Search>();

		s->handle = handle;
		s->request = std::move(_request);
		s->callback = std::move(_callback);

		{
			std::unique_lock lock(m_searchesMutex);
			m_searches.insert({ s->handle, s });
		}

		runOnLoaderThread([this, s]
		{
			executeSearch(*s);
		});

		return handle;
	}

	SearchHandle DB::findDatasourceForPatch(const PatchPtr& _patch, SearchCallback&& _callback)
	{
		SearchRequest req;
		req.patch = _patch;
		return search(std::move(req), std::move(_callback));
	}

	void DB::cancelSearch(const uint32_t _handle)
	{
		if(_handle == g_invalidSearchHandle)
			return;

		std::unique_lock lock(m_searchesMutex);

		// only remember the handle as cancelled if the search may still be picked up by executeSearch
		// later (i.e. it's still queued/running). A search that has already completed will never be
		// looked at again, so tracking it here would leak the handle in m_cancelledSearches forever.
		const auto it = m_searches.find(_handle);
		if(it != m_searches.end() && it->second->state != SearchState::Completed)
			m_cancelledSearches.insert(_handle);

		m_searches.erase(_handle);
	}

	std::shared_ptr<Search> DB::getSearch(const SearchHandle _handle)
	{
		std::shared_lock lock(m_searchesMutex);
		const auto it = m_searches.find(_handle);
		if (it == m_searches.end())
			return {};
		return it->second;
	}

	std::shared_ptr<Search> DB::getSearch(const DataSource& _dataSource)
	{
		std::shared_lock lock(m_searchesMutex);

		for (const auto& it : m_searches)
		{
			const auto& search = it.second;
			if(!search->request.sourceNode)
				continue;
			if(*search->request.sourceNode == _dataSource)
				return search;
		}
		return nullptr;
	}

	void DB::copyPatchesTo(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches, int _insertRow/* = -1*/, const std::function<void(const std::vector<PatchPtr>&)>& _successCallback/* = {}*/)
	{
		if (_ds->type != SourceType::LocalStorage)
			return;

		runOnLoaderThread([this, _ds, _patches, _insertRow, _successCallback]
		{
			{
				std::shared_lock lockDs(m_dataSourcesMutex);
				const auto itDs = m_dataSources.find(*_ds);
				if (itDs == m_dataSources.end())
					return;
			}

			std::unique_lock lock(m_patchesMutex);
			// filter out all patches that are already part of _ds
			std::vector<PatchPtr> patchesToAdd;
			patchesToAdd.reserve(_patches.size());

			for (const auto& patch : _patches)
			{
				if (_ds->contains(patch))
					continue;

				patchesToAdd.push_back(patch);
			}

			if(patchesToAdd.empty())
				return;

			std::vector<PatchPtr> newPatches;
			newPatches.reserve(patchesToAdd.size());

			uint32_t newPatchProgramNumber = _insertRow >= 0 ? static_cast<uint32_t>(_insertRow) : _ds->getMaxProgramNumber() + 1;

			if(newPatchProgramNumber > _ds->getMaxProgramNumber() + 1)
				newPatchProgramNumber = _ds->getMaxProgramNumber() + 1;

			_ds->makeSpaceForNewPatches(newPatchProgramNumber, static_cast<uint32_t>(patchesToAdd.size()));

			for (const auto& patch : patchesToAdd)
			{
				auto [newPatch, newMods] = patch->createCopy(_ds);

				newPatch->program = newPatchProgramNumber++;

				newPatches.push_back(newPatch);
			}

			indexPatches(newPatches);
			_ds->createConsecutiveProgramNumbers();
			lock.unlock();

			if(_successCallback)
			{
				runOnUiThread([_successCallback, newPatches]
				{
					_successCallback(newPatches);
				});
			}

			saveJson();
		});
	}

	void DB::removePatches(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches)
	{
		if (_ds->type != SourceType::LocalStorage)
			return;

		runOnLoaderThread([this, _ds, _patches]
		{
			{
				std::shared_lock lockDs(m_dataSourcesMutex);
				const auto itDs = m_dataSources.find(*_ds);
				if (itDs == m_dataSources.end())
					return;
			}

			{
				std::vector<PatchPtr> removedPatches;
				removedPatches.reserve(_patches.size());

				std::unique_lock lock(m_patchesMutex);

				for (const auto& patch : _patches)
				{
					if(_ds->patches.erase(patch))
						removedPatches.emplace_back(patch);
				}

				if (removedPatches.empty())
					return;

				removePatchesFromSearches(removedPatches);
				preservePatchModifications(removedPatches);

				{
					std::unique_lock lockUi(m_uiMutex);
					m_dirty.patches = true;
				}
			}

			saveJson();
		});
	}

	bool DB::movePatchesTo(const uint32_t _position, const std::vector<PatchPtr>& _patches)
	{
		if(_patches.empty())
			return false;

		{
			std::unique_lock lock(m_patchesMutex);

			const auto ds = _patches.front()->source.lock();

			if(!ds || ds->type != SourceType::LocalStorage)
				return false;

			if(!ds->movePatchesTo(_position, _patches))
				return false;
		}

		{
			std::unique_lock lockUi(m_uiMutex);
			m_dirty.dataSources = true;
		}

		runOnLoaderThread([this]
		{
			saveJson();
		});

		return true;
	}

	bool DB::isValid(const PatchPtr& _patch)
	{
		if (!_patch)
			return false;
		if (_patch->getName().empty())
			return false;
		if (_patch->sysex.empty())
			return false;
		if (_patch->sysex.front() != 0xf0)
			return false;
		if (_patch->sysex.back() != 0xf7)
			return false;
		return true;
	}

	PatchPtr DB::requestPatchForPart(const uint32_t _part, const uint64_t _userData)
	{
		Data data;
		if (!requestPatchForPart(data, _part, _userData) || data.empty())
			return {};
		return createPatch(std::move(data), {});
	}

	PatchPtr DB::createPatch(Data&& _sysex, const std::string& _defaultPatchName)
	{
		auto patch = initializePatch(std::move(_sysex), _defaultPatchName);

		[[maybe_unused]] const bool hasHash = !patch || patch->hash != PatchHash{};
		assert(hasHash && "initializePatch has to set Patch::hash");

		return patch;
	}

	void DB::getTags(const TagType _type, std::set<Tag>& _tags)
	{
		_tags.clear();

		std::shared_lock lock(m_patchesMutex);
		const auto it = m_tags.find(_type);
		if (it == m_tags.end())
			return;

		_tags = it->second;
	}

	bool DB::modifyTags(const std::vector<PatchPtr>& _patches, const TypedTags& _tags)
	{
		if(_tags.empty())
			return false;

		std::vector<PatchPtr> changed;
		changed.reserve(_patches.size());

		std::unique_lock lock(m_patchesMutex);

		for (const auto& patch : _patches)
		{
			if(patch->source.expired())
				continue;

			auto mods = patch->modifications;

			if(!mods)
			{
				mods = std::make_shared<PatchModifications>();
				assign(patch, mods);
			}

			if (!mods->modifyTags(_tags))
				continue;

			changed.push_back(patch);
		}

		if(!changed.empty())
		{
			updateSearches(changed);
		}

		lock.unlock();

		if(!changed.empty())
			runOnLoaderThread([this]{ saveJson(); });

		return true;
	}

	bool DB::renamePatch(const PatchPtr& _patch, const std::string& _name)
	{
		if(_patch->getName() == _name)
			return false;

		if(_name.empty())
			return false;

		{
			std::unique_lock lock(m_patchesMutex);

			const auto ds = _patch->source.lock();
			if(!ds)
				return false;

			auto mods = _patch->modifications;
			if(!mods)
			{
				mods = std::make_shared<PatchModifications>();
				assign(_patch, mods);
			}

			mods->name = _name;

			updateSearches({_patch});
		}

		runOnLoaderThread([this]
		{
			saveJson();
		});

		return true;
	}

	bool DB::replacePatch(const PatchPtr& _existing, const PatchPtr& _new)
	{
		if(!_existing || !_new)
			return false;

		if(_existing == _new)
			return false;

		const auto ds = _existing->source.lock();

		if(!ds || ds->type != SourceType::LocalStorage)
			return false;

		std::unique_lock lock(m_patchesMutex);

		_existing->replaceData(*_new);

		if(_existing->modifications)
			_existing->modifications->name.clear();

		updateSearches({_existing});

		runOnLoaderThread([this]
		{
			saveJson();
		});

		return true;
	}

	SearchHandle DB::search(SearchRequest&& _request)
	{
		return search(std::move(_request), [](const Search&) {});
	}

	bool DB::loadData(DataList& _results, const DataSourceNodePtr& _ds)
	{
		return loadData(_results, *_ds);
	}

	bool DB::loadData(DataList& _results, const DataSource& _ds)
	{
		switch (_ds.type)
		{
		case SourceType::Rom:
			return loadRomData(_results, _ds.bank, g_invalidProgram);
		case SourceType::File:
			return loadFile(_results, _ds.name);
		case SourceType::Invalid:
		case SourceType::Folder:
		case SourceType::Count:
			return false;
		case SourceType::LocalStorage:
			return loadLocalStorage(_results, _ds);
		}
		return false;
	}

	bool DB::loadFile(DataList& _results, const std::string& _file)
	{
		const auto size = baseLib::filesystem::getFileSize(_file);

		// unlikely that a 8mb file has useful data for us, skip
		if (!size || size >= static_cast<size_t>(8 * 1024 * 1024))
			return false;

		Data data;
		if (!baseLib::filesystem::readFile(data, _file) || data.empty())
			return false;

		return parseFileData(_results, data, baseLib::filesystem::getFilenameWithoutPath(_file));
	}

	bool DB::loadLocalStorage(DataList& _results, const DataSource& _ds)
	{
		const auto file = getLocalStorageFile(_ds);

		Data data;
		if (!baseLib::filesystem::readFile(data, file.getFullPathName().toStdString()))
			return false;

		return parseFileData(_results, data, file.getFileNameWithoutExtension().toStdString());
	}

	bool DB::loadFolder(const DataSourceNodePtr& _folder)
	{
		assert(_folder->type == SourceType::Folder);

		std::vector<std::string> files;
		baseLib::filesystem::findFiles(files, _folder->name, {}, 0, 0);

		for (const auto& file : files)
		{
			const auto child = std::make_shared<DataSourceNode>();
			child->setParent(_folder);
			child->name = file;
			child->origin = DataSourceOrigin::Autogenerated;

			if(baseLib::filesystem::isDirectory(file))
				child->type = SourceType::Folder;
			else
				child->type = SourceType::File;

			addDataSource(child);
		}

		return !files.empty();
	}

	bool DB::parseFileData(DataList& _results, const Data& _data, const std::string& _filename)
	{
		return synthLib::MidiToSysex::extractSysexFromData(_results, _data);
	}

	void DB::startLoaderThread(const juce::File& _migrateFromDir/* = {}*/)
	{
		m_romDataVersion = getRomDataVersion();

		// queued before the start: jobs queued earlier must not all be done before this one is queued, uiProcess()
		// would take that for the end of the load
		runOnLoaderThread([this, _migrateFromDir]
		{
			if(g_cacheEnabled && loadCache())
			{
				// the cache matches the files, see loadCache(): they hold what this instance has, the base of saveJson()
				std::vector<DataSourceNodePtr> dataSources;
				getDataSources(dataSources);

				for (const auto& ds : dataSources)
				{
					if(ds->type == SourceType::LocalStorage)
					{
						std::vector<PatchPtr> patches;
						{
							std::shared_lock lock(m_patchesMutex);
							patches.assign(ds->patches.begin(), ds->patches.end());
						}
						DataSource::sortByProgram(patches);
						m_userBankBases[getLocalStorageFile(*ds).getFullPathName().toStdString()] = getUserBankEntries(patches);
					}
					else if(ds->type == SourceType::File && !ds->patches.empty())
					{
						m_fileJsonBases[getJsonFile(*ds).getFullPathName().toStdString()] = flattenJson(createJson(ds));
					}
				}
			}
			else
			{
				if(!loadJson())
				{
					if(_migrateFromDir.isDirectory())
					{
						m_settingsDir.createDirectory();

						std::vector<std::string> files;
						baseLib::filesystem::getDirectoryEntries(files, _migrateFromDir.getFullPathName().toStdString());

						std::vector<juce::File> toBeDeleted;

						for (const auto& file : files)
						{
							if(baseLib::filesystem::hasExtension(file, ".cache"))
							{
								juce::File f(file);
								f.deleteFile();
								continue;
							}

							if(!baseLib::filesystem::hasExtension(file, ".json") && !baseLib::filesystem::hasExtension(file, ".syx"))
								continue;

							juce::File fileFrom(file);
							juce::File fileTo(m_settingsDir.getChildFile(fileFrom.getFileName()));

							if(!fileFrom.copyFileTo(fileTo))
								return;

							toBeDeleted.push_back(fileFrom);
						}

						if(loadJson())
						{
							for (auto& f : toBeDeleted)
								f.deleteFile();
						}
					}
				}
			}
		});

		m_loader.start();
	}

	void DB::stopLoaderThread()
	{
		m_loader.destroy();
	}

	void DB::runOnLoaderThread(std::function<void()>&& _func)
	{
		++m_loaderJobsQueued;

		m_loader.add([this, f = std::move(_func)]
		{
			f();
			++m_loaderJobsDone;
		});
	}

	void DB::runOnUiThread(const std::function<void()>& _func)
	{
		std::unique_lock lock(m_uiMutex);
		m_uiFuncs.push_back(_func);
	}

	void DB::addDataSource(const DataSourceNodePtr& _ds)
	{
		if (m_loader.destroyed())
			return;

		auto ds = _ds;

		bool dsExists;

		{
			std::unique_lock lockDs(m_dataSourcesMutex);

			const auto itExisting = m_dataSources.find(*ds);

			dsExists = itExisting != m_dataSources.end();

			if (dsExists)
			{
				// two things can happen here:
				// * a child DS already exists and the one being added has a parent that was previously unknown to the existing DS
				// * a DS is added again (for example manually requested by a user) even though it already exists because of a parent DS added earlier

				ds = itExisting->second;

				if(_ds->origin == DataSourceOrigin::Manual)
				{
					// user manually added a DS that already exists as a child
					assert(!_ds->hasParent());
					ds->origin = _ds->origin;
				}
				else if(_ds->hasParent() && !ds->hasParent())
				{
					// a parent datasource is added and this DS previously didn't have a parent
					ds->setParent(_ds->getParent());
				}
				else
				{
					// nothing to be done
					assert(_ds->getParent().get() == ds->getParent().get());
					return;
				}

				std::unique_lock lockUi(m_uiMutex);
				m_dirty.dataSources = true;
			}
		}

		auto addDsToList = [&]
		{
			if (dsExists)
				return;

			std::unique_lock lockDs(m_dataSourcesMutex);

			m_dataSources.insert({ *ds, ds });

			// apply a pending MIDI bank assignment: the one of this bank of this ROM, else one saved before assignments
			// knew their ROM, which goes to the first ROM that has the bank
			const auto key = midiBankKey(*ds);
			auto itPending = m_pendingMidiBankAssignments.find(key);
			if(itPending == m_pendingMidiBankAssignments.end() && !ds->romName.empty())
				itPending = m_pendingMidiBankAssignments.find({key.first, {}});

			if(itPending != m_pendingMidiBankAssignments.end())
			{
				// a number that another datasource got in the meantime stays with that one
				const auto taken = std::any_of(m_dataSources.begin(), m_dataSources.end(), [&](const auto& _it)
				{
					return _it.second != ds && _it.second->midiBankNumber == itPending->second;
				});

				if(!taken)
					ds->midiBankNumber = itPending->second;

				m_pendingMidiBankAssignments.erase(itPending);
			}

			std::unique_lock lockUi(m_uiMutex);
			m_dirty.dataSources = true;

			dsExists = true;
		};

		if (ds->type == SourceType::Folder)
		{
			addDsToList();
			loadFolder(ds);
			return;
		}

		// always add DS if manually requested by user
		if (ds->origin == DataSourceOrigin::Manual)
			addDsToList();

		const auto patches = createPatches(ds);

		if (!patches.empty())
		{
			addDsToList();
			loadPatchModifications(ds, patches);

			// what this instance read, the base of saveJson()
			if(ds->type == SourceType::LocalStorage)
				m_userBankBases[getLocalStorageFile(*ds).getFullPathName().toStdString()] = getUserBankEntries(patches);

			std::unique_lock lock(m_patchesMutex);
			ds->patches.insert(patches.begin(), patches.end());
			indexPatches(patches);
			// A source that had to be loaded is not in the cache yet (or was
			// dropped from it): the cache needs rewriting at shutdown.
			m_cacheDirty = true;
		}
	}

	std::vector<PatchPtr> DB::createPatches(const DataSourceNodePtr& _ds)
	{
		DataList data;

		if(!loadData(data, _ds) || data.empty())
			return {};

		std::vector<PatchPtr> patches;
		patches.reserve(data.size());

		const std::string defaultName = data.size() == 1 ? baseLib::filesystem::stripExtension(baseLib::filesystem::getFilenameWithoutPath(_ds->name)) : "";

		for (uint32_t p = 0; p < data.size(); ++p)
		{
			if (const auto patch = createPatch(std::move(data[p]), defaultName))
			{
				patch->source = _ds->weak_from_this();

				if(isValid(patch))
				{
					patch->program = p;
					patches.push_back(patch);
				}
			}
		}

		return patches;
	}

	std::vector<PatchPtr> DB::readPatches(const DataSourceNodePtr& _ds)
	{
		auto patches = createPatches(_ds);

		std::map<PatchKey, PatchModificationsPtr> patchModifications;
		juce::var json;

		if(patches.empty() || !readPatchModifications(patchModifications, json, _ds))
			return patches;

		for (const auto& patch : patches)
		{
			const auto it = findModifications(patchModifications, *patch);
			if(it == patchModifications.end())
				continue;
			assign(patch, it->second);
			patchModifications.erase(it);
		}

		return patches;
	}

	void DB::replacePatches(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches)
	{
		std::vector<PatchPtr> removed;

		{
			std::unique_lock lock(m_patchesMutex);
			removed.assign(_ds->patches.begin(), _ds->patches.end());
			_ds->patches.clear();
			_ds->patches.insert(_patches.begin(), _patches.end());
			indexPatches(_patches);
		}

		removePatchesFromSearches(removed);

		std::unique_lock lockUi(m_uiMutex);
		m_dirty.patches = true;
	}

	void DB::markSearchesDirty(const std::vector<PatchPtr>& _patches)
	{
		// a patch that changed but still matches does not change the results, the list that shows it needs to know
		std::set<SearchHandle> searches;
		{
			std::shared_lock lockSearches(m_searchesMutex);

			for (const auto& [handle, search] : m_searches)
			{
				std::shared_lock lockResults(search->resultsMutex);

				for (const auto& patch : _patches)
				{
					if(search->results.find(patch) == search->results.end())
						continue;
					searches.insert(handle);
					break;
				}
			}
		}

		std::unique_lock lockUi(m_uiMutex);
		m_dirty.patches = true;
		m_dirty.searches.insert(searches.begin(), searches.end());
	}

	std::map<PatchKey, PatchModificationsPtr>::iterator DB::findModifications(
		std::map<PatchKey, PatchModificationsPtr>& _modifications, const Patch& _patch)
	{
		PatchKey key(_patch);

		const auto it = _modifications.find(key);
		if (it != _modifications.end() || key.hash == PatchHash{})
			return it;

		key.hash.fill(0);
		return _modifications.find(key);
	}

	void DB::indexPatches(const std::vector<PatchPtr>& _patches)
	{
		for (const auto& patch : _patches)
		{
			// find modification and apply it to the patch
			const auto itMod = findModifications(m_patchModifications, *patch);
			if (itMod != m_patchModifications.end())
			{
				auto mods = itMod->second;
				assign(patch, mods);

				m_patchModifications.erase(itMod);
			}

			// add to all known categories, tags, etc
			for (const auto& it : patch->getTags().get())
			{
				const auto type = it.first;
				const auto& tags = it.second;

				for (const auto& tag : tags.getAdded())
					internalAddTag(type, tag);
			}
		}

		// add to ongoing searches
		updateSearches(_patches);
	}

	bool DB::removePatch(const PatchPtr& _patch)
	{
		std::unique_lock lock(m_patchesMutex);

		const auto itDs = m_dataSources.find(*_patch->source.lock());

		if(itDs == m_dataSources.end())
			return false;

		const auto& ds = itDs->second;
		auto& patches = ds->patches;

		const auto it = patches.find(_patch);
		if (it == patches.end())
			return false;

		preservePatchModifications(_patch);

		patches.erase(it);

		removePatchesFromSearches({ _patch });

		std::unique_lock lockUi(m_uiMutex);
		m_dirty.patches = true;

		return true;
	}

	bool DB::internalAddTag(TagType _type, const Tag& _tag)
	{
		const auto itType = m_tags.find(_type);

		if (itType == m_tags.end())
		{
			m_tags.insert({ _type, {_tag} });

			std::unique_lock lockUi(m_uiMutex);
			m_dirty.tags.insert(_type);
			return true;
		}

		auto& tags = itType->second;

		if (tags.find(_tag) != tags.end())
			return false;

		tags.insert(_tag);
		std::unique_lock lockUi(m_uiMutex);
		m_dirty.tags.insert(_type);

		return true;
	}

	bool DB::internalRemoveTag(const TagType _type, const Tag& _tag)
	{
		const auto& itType = m_tags.find(_type);

		if (itType == m_tags.end())
			return false;

		auto& tags = itType->second;
		const auto itTag = tags.find(_tag);

		if (itTag == tags.end())
			return false;

		tags.erase(itTag);

		std::unique_lock lockUi(m_uiMutex);
		m_dirty.tags.insert(_type);

		return true;
	}

	bool DB::executeSearch(Search& _search)
	{
		_search.state = SearchState::Running;

		const auto reqPatch = _search.request.patch;
		if(reqPatch)
		{
			// we're searching by patch content to find patches within datasources
			SearchResult results;

			std::shared_lock lockDs(m_dataSourcesMutex);

			for (const auto& [_, ds] : m_dataSources)
			{
				for (const auto& patch : ds->patches)
				{
					if(matchesPatchContent(reqPatch, patch))
						results.insert(patch);
				}
			}

			if(!results.empty())
			{
				std::unique_lock searchLock(_search.resultsMutex);
				std::swap(_search.results, results);
			}

			_search.setCompleted();

			std::unique_lock lockUi(m_uiMutex);
			m_dirty.searches.insert(_search.handle);
			return true;
		}

		auto searchInDs = [&](const DataSourceNodePtr& _ds)
		{
			if(!_search.request.sourceNode && _search.getSourceType() != SourceType::Invalid)
			{
				if(_ds->type != _search.request.sourceType)
					return true;
			}

			bool isCancelled;
			{
				std::shared_lock lockSearches(m_searchesMutex);
				const auto it = m_cancelledSearches.find(_search.handle);
				isCancelled = it != m_cancelledSearches.end();
				if(isCancelled)
					m_cancelledSearches.erase(it);
			}

			if(isCancelled)
			{
				_search.state = SearchState::Cancelled;
				std::unique_lock lockUi(m_uiMutex);
				m_dirty.searches.insert(_search.handle);
				return false;
			}

			for (const auto& patchPtr : _ds->patches)
			{
				const auto* patch = patchPtr.get();
				assert(patch);

				if(_search.request.match(*patch))
				{
					std::unique_lock searchLock(_search.resultsMutex);
					_search.results.insert(patchPtr);
				}
			}
			return true;
		};

		if(_search.request.sourceNode && (_search.getSourceType() == SourceType::File || _search.getSourceType() == SourceType::LocalStorage))
		{
			const auto& it = m_dataSources.find(*_search.request.sourceNode);

			if(it == m_dataSources.end())
			{
				_search.setCompleted();
				return false;
			}

			if(!searchInDs(it->second))
				return false;
		}
		else
		{
			for (const auto& it : m_dataSources)
			{
				if(!searchInDs(it.second))
					return false;
			}
		}

		_search.setCompleted();

		{
			std::unique_lock lockUi(m_uiMutex);
			m_dirty.searches.insert(_search.handle);
		}

		return true;
	}

	bool DB::matchesPatchContent(const PatchPtr& _requestPatch, const PatchPtr& _patch) const
	{
		if(_patch->hash == _requestPatch->hash)
			return true;

		// if patches are not 100% identical, they might still be the same patch as unknown/unused data in dumps might have different values
		return _patch->sysex.size() == _requestPatch->sysex.size() && _patch->getName() == _requestPatch->getName() && equals(_patch, _requestPatch);
	}

	void DB::updateSearches(const std::vector<PatchPtr>& _patches)
	{
		std::shared_lock lockSearches(m_searchesMutex);

		std::set<SearchHandle> dirtySearches;

		for (const auto& it : m_searches)
		{
			const auto handle = it.first;
			auto& search = it.second;

			bool searchDirty = false;

			for (const auto& patch : _patches)
			{
				// a search by content matches by content here too, SearchRequest::match() does not look at it
				const auto& reqPatch = search->request.patch;
				const auto match = reqPatch ? matchesPatchContent(reqPatch, patch) : search->request.match(*patch);

				bool countChanged;

				{
					std::unique_lock lock(search->resultsMutex);
					const auto oldCount = search->results.size();

					if (match)
						search->results.insert(patch);
					else
						search->results.erase(patch);

					const auto newCount = search->results.size();
					countChanged = newCount != oldCount;
				}

				if (countChanged)
				{
					searchDirty = true;
				}
				else
				{
					// this type of search is used to indicate that a patch has changed its properties, mark as dirty in this case too
					if(search->request.patch == patch)
						searchDirty = true;
				}
			}
			if (searchDirty)
				dirtySearches.insert(handle);
		}

		if (dirtySearches.empty())
			return;

		std::unique_lock lockUi(m_uiMutex);

		for (SearchHandle dirtySearch : dirtySearches)
			m_dirty.searches.insert(dirtySearch);
	}

	bool DB::removePatchesFromSearches(const std::vector<PatchPtr>& _keys)
	{
		bool res = false;

		std::shared_lock lockSearches(m_searchesMutex);

		for (auto& itSearches : m_searches)
		{
			const auto& search = itSearches.second;

			bool countChanged;
			{
				std::unique_lock lockResults(search->resultsMutex);
				const auto oldCount = search->results.size();

				for (const auto& key : _keys)
					search->results.erase(key);

				const auto newCount = search->results.size();
				countChanged = newCount != oldCount;
			}

			if (countChanged)
			{
				res = true;
				std::unique_lock lockUi(m_uiMutex);
				m_dirty.searches.insert(itSearches.first);
			}
		}
		return res;
	}

	void DB::preservePatchModifications(const PatchPtr& _patch)
	{
		auto mods = _patch->modifications;

		if(!mods || mods->empty())
			return;

		mods->patch.reset();
		mods->updateCache();

		m_patchModifications.insert({PatchKey(*_patch), mods});
	}

	void DB::preservePatchModifications(const std::vector<PatchPtr>& _patches)
	{
		for (const auto& patch : _patches)
			preservePatchModifications(patch);
	}

	Color DB::getTagColorInternal(const TagType _type, const Tag& _tag) const
	{
		const auto itType = m_tagColors.find(_type);
		if(itType == m_tagColors.end())
			return 0;
		const auto itTag = itType->second.find(_tag);
		if(itTag == itType->second.end())
			return 0;
		return itTag->second;
	}

	bool DB::loadJson()
	{
		bool success = true;

		const auto jsonFile = getJsonFile();

		{
			// not while another instance writes it, see saveJson()
			const baseLib::FileLock lock(getLockFile().getFullPathName().toStdString(), g_lockTimeoutMs);

			if(!jsonFile.existsAsFile())
				return false;

			m_jsonText = jsonFile.loadFileAsString().toStdString();
		}

		const auto json = juce::JSON::parse(juce::String(m_jsonText));

		// what this instance read, the base of saveJson()
		m_jsonBase = flattenJson(json);

		if(const auto* datasources = json["datasources"].getArray())
		{
			for(int i=0; i<datasources->size(); ++i)
			{
				const auto var = datasources->getUnchecked(i);

				DataSource ds;

				ds.type = toSourceType(var["type"].toString().toStdString());
				ds.name = var["name"].toString().toStdString();
				ds.origin = DataSourceOrigin::Manual;

				if (ds.type != SourceType::Invalid && !ds.name.empty())
				{
					// listed in the json until it is loaded, a saveJson() that runs first would take it for one that this
					// instance removed
					m_queuedDataSources.insert(ds);

					runOnLoaderThread([this, ds]
					{
						// another instance removed it meanwhile, see applyJson()
						if(!m_queuedDataSources.erase(ds))
							return;

						addDataSource(std::make_shared<DataSourceNode>(ds));
					});
				}
				else
				{
					LOG("Unexpected data source type " << toString(ds.type) << " with name '" << ds.name << "'");
					success = false;
				}
			}
		}

		{
			std::unique_lock lockPatches(m_patchesMutex);

			if(auto* tags = json["tags"].getDynamicObject())
			{
				const auto& props = tags->getProperties();
				for (const auto& it : props)
				{
					const auto strType = it.name.toString().toStdString();
					const auto type = toTagType(strType);

					const auto* tagsArray = it.value.getArray();
					if(tagsArray)
					{
						std::set<Tag> newTags;
						for(int i=0; i<tagsArray->size(); ++i)
						{
							const auto tag = tagsArray->getUnchecked(i).toString().toStdString();
							newTags.insert(tag);
						}
						m_tags.insert({ type, newTags });
						m_dirty.tags.insert(type);
					}
					else
					{
						LOG("Unexpected empty tags for tag type " << strType);
						success = false;
					}
				}
			}

			if(auto* tagColors = json["tagColors"].getDynamicObject())
			{
				const auto& props = tagColors->getProperties();

				for (const auto& it : props)
				{
					const auto strType = it.name.toString().toStdString();
					const auto type = toTagType(strType);

					auto* colors = it.value.getDynamicObject();
					if(colors)
					{
						std::unordered_map<Tag, Color> newTags;
						for (const auto& itCol : colors->getProperties())
						{
							const auto tag = itCol.name.toString().toStdString();
							const auto col = static_cast<juce::int64>(itCol.value);
							if(!tag.empty() && col != g_invalidColor && col >= std::numeric_limits<Color>::min() && col <= std::numeric_limits<Color>::max())
								newTags[tag] = static_cast<Color>(col);
						}
						m_tagColors[type] = newTags;
						m_dirty.tags.insert(type);
					}
					else
					{
						LOG("Unexpected empty tags for tag type " << strType);
						success = false;
					}
				}
			}

			if(!loadPatchModifications(m_patchModifications, json))
				success = false;
		}

		// load MIDI bank assignments (applied to datasources as they become available)
		if(const auto* bankAssignments = json["midiBankAssignments"].getArray())
		{
			std::unique_lock lockDs(m_dataSourcesMutex);
			for(int i=0; i<bankAssignments->size(); ++i)
			{
				const auto var = bankAssignments->getUnchecked(i);

				DataSource key;
				key.type = toSourceType(var["type"].toString().toStdString());
				key.name = var["name"].toString().toStdString();
				key.bank = static_cast<uint32_t>(static_cast<int>(var["bank"]));

				// empty in entries saved before assignments knew their ROM
				const auto rom = var["rom"].toString().toStdString();

				const auto midiBankNumber = static_cast<uint32_t>(static_cast<int>(var["midiBankNumber"]));

				// out of reach of a bank select, such as the bank index that the ROM Arrangements of the Virus had as
				// their MIDI bank number up to 2.2.27
				if(midiBankNumber >= g_midiBankNumberCount)
					continue;

				// try to apply immediately if datasource already exists
				const auto it = m_dataSources.find(key);
				if(it != m_dataSources.end() && (rom.empty() || rom == it->second->romName))
					it->second->midiBankNumber = midiBankNumber;
				else
					m_pendingMidiBankAssignments.insert({{key, rom}, midiBankNumber});
			}
		}

		return success;
	}

	bool DB::loadPatchModifications(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches)
	{
		if(_patches.empty())
			return true;

		std::map<PatchKey, PatchModificationsPtr> patchModifications;
		juce::var json;

		if(!readPatchModifications(patchModifications, json, _ds))
			return false;

		// what this instance read, the base of saveJson()
		if(_ds->type == SourceType::File)
			m_fileJsonBases[getJsonFile(*_ds).getFullPathName().toStdString()] = flattenJson(json);

		// apply modifications to patches
		for (const auto& patch : _patches)
		{
			const auto it = findModifications(patchModifications, *patch);
			if(it != patchModifications.end())
			{
				assign(patch, it->second);
				patchModifications.erase(it);

				if(patchModifications.empty())
					break;
			}
		}

		if(!patchModifications.empty())
		{
			// any patch modification that we couldn't apply to a patch is added to the global modifications
			for (const auto& patchModification : patchModifications)
				m_patchModifications.insert(patchModification);
		}

		return true;
	}

	bool DB::readPatchModifications(std::map<PatchKey, PatchModificationsPtr>& _patchModifications, juce::var& _json, const DataSourceNodePtr& _ds) const
	{
		const auto file = getJsonFile(*_ds);
		if(file.getFileName().isEmpty())
			return false;

		if(!file.exists())
			return true;

		_json = juce::JSON::parse(file);

		return loadPatchModifications(_patchModifications, _json, _ds);
	}

	bool DB::loadPatchModifications(std::map<PatchKey, PatchModificationsPtr>& _patchModifications, const juce::var& _parentNode, const DataSourceNodePtr& _dataSource/* = nullptr*/)
	{
		auto* patches = _parentNode["patches"].getDynamicObject();
		if(!patches)
			return true;

		bool success = true;

		const auto& props = patches->getProperties();
		for (const auto& it : props)
		{
			const auto strKey = it.name.toString().toStdString();
			const auto var = it.value;

			auto key = PatchKey::fromString(strKey, _dataSource);

			auto mods = std::make_shared<PatchModifications>();

			if (!mods->deserialize(var))
			{
				LOG("Failed to parse patch modifications for key " << strKey);
				success = false;
				continue;
			}

			if(!key.isValid())
			{
				LOG("Failed to parse patch key from string " << strKey);
				success = false;
			}

			_patchModifications.insert({ key, mods });
		}

		return success;
	}

	bool DB::deleteFile(const juce::File& _file)
	{
		if (!_file.existsAsFile())
			return true;
		if (_file.deleteFile())
			return true;

		pushError("Failed to delete file:\n" + _file.getFullPathName().toStdString());
		return false;
	}

	bool DB::saveJson()
	{
		// Other instances of the plugin save their changes to the same files. Each one merges what the others wrote
		// since it last read or wrote the files with what it changed itself, and takes over what they changed, the lock
		// keeps their reads and writes apart. One that hangs (stopped in a debugger) must not hang this one: after the
		// timeout it goes on unlocked, as before the lock existed (BUG-10626)
		const baseLib::FileLock lock(getLockFile().getFullPathName().toStdString(), g_lockTimeoutMs);

		m_settingsDir.createDirectory();

		// Each write gives the global json a new revision, it tells whether another instance wrote any of the files. A
		// file that is missing or that cannot be read is no change of another instance, it does not mean that another
		// one removed everything
		const auto jsonFile = getJsonFile();
		const auto theirsText = jsonFile.existsAsFile() ? jsonFile.loadFileAsString().toStdString() : std::string();

		juce::var theirsJson;
		const auto readable = !theirsText.empty() && juce::JSON::parse(juce::String(theirsText), theirsJson).wasOk() && theirsJson.isObject();
		const auto othersWrote = readable && theirsText != m_jsonText;

		bool wrote = false;
		std::set<DataSourceNodePtr> modificationsInGlobalJson;

		std::vector<DataSourceNodePtr> dataSources;
		getDataSources(dataSources);

		for (const auto& ds : dataSources)
		{
			if(ds->type == SourceType::LocalStorage)
				syncUserBank(ds, othersWrote, wrote);
			else if(ds->type == SourceType::File)
				syncFileJson(ds, othersWrote, wrote, modificationsInGlobalJson);
		}

		const auto ours = flattenJson(createJson(modificationsInGlobalJson));
		const auto theirs = othersWrote ? flattenJson(theirsJson) : m_jsonBase;
		const auto merged = othersWrote ? merge(m_jsonBase, ours, theirs) : ours;

		if(merged != ours)
			applyJson(unflattenJson(ours), unflattenJson(merged));

		if(wrote || merged != theirs || !readable)
		{
			auto json = unflattenJson(merged);
			json.getDynamicObject()->setProperty("revision", juce::Random::getSystemRandom().nextInt64());

			if(!saveJson(jsonFile, json.getDynamicObject()))
				return false;

			// as written, with the line ends of the platform
			m_jsonText = jsonFile.loadFileAsString().toStdString();

			// a cache goes with the files it was saved with, see loadCache()
			deleteFile(getCacheFile());
		}
		else
		{
			m_jsonText = theirsText;
		}

		m_jsonBase = merged;
		m_cacheDirty = true;

		return true;
	}

	juce::var DB::createJson(const std::set<DataSourceNodePtr>& _modificationsInGlobalJson)
	{
		auto* json = new juce::DynamicObject();
		const juce::var result(json);

		std::shared_lock lockDs(m_dataSourcesMutex);
		std::shared_lock lockP(m_patchesMutex);

		auto patchModifications = m_patchModifications;

		juce::Array<juce::var> dss;

		for (const auto& it : m_dataSources)
		{
			const auto& dataSource = it.second;

			// a file and a user bank have a json of their own for them, see syncFileJson() and syncUserBank()
			const auto ownJson = (dataSource->type == SourceType::File || dataSource->type == SourceType::LocalStorage) &&
				_modificationsInGlobalJson.find(dataSource) == _modificationsInGlobalJson.end();

			if(!ownJson)
			{
				for (const auto& patch : dataSource->patches)
				{
					if(!patch->modifications || patch->modifications->empty())
						continue;

					patchModifications.insert({PatchKey(*patch), patch->modifications});
				}
			}

			if (dataSource->origin != DataSourceOrigin::Manual)
				continue;

			if (dataSource->type == SourceType::Rom)
				continue;

			auto* o = new juce::DynamicObject();

			o->setProperty("type", juce::String(toString(dataSource->type)));
			o->setProperty("name", juce::String(dataSource->name));

			dss.add(o);
		}

		// not loaded yet, see loadJson()
		for (const auto& ds : m_queuedDataSources)
		{
			auto* o = new juce::DynamicObject();

			o->setProperty("type", juce::String(toString(ds.type)));
			o->setProperty("name", juce::String(ds.name));

			dss.add(o);
		}

		json->setProperty("datasources", dss);

		// save MIDI bank assignments for all datasources (including ROM), and those still waiting for their
		// datasource, such as the ROM banks of a ROM that is not loaded right now
		juce::Array<juce::var> bankAssignments;

		const auto addBankAssignment = [&bankAssignments](const DataSource& _ds, const std::string& _rom, const uint32_t _midiBankNumber)
		{
			auto* o = new juce::DynamicObject();
			o->setProperty("type", juce::String(toString(_ds.type)));
			o->setProperty("name", juce::String(_ds.name));
			o->setProperty("bank", static_cast<int>(_ds.bank));
			if (!_rom.empty())
				o->setProperty("rom", juce::String(_rom));
			o->setProperty("midiBankNumber", static_cast<int>(_midiBankNumber));
			bankAssignments.add(o);
		};

		for (const auto& it : m_dataSources)
		{
			const auto& dataSource = it.second;
			if (dataSource->midiBankNumber != g_invalidMidiBankNumber)
				addBankAssignment(*dataSource, dataSource->romName, dataSource->midiBankNumber);
		}

		for (const auto& [key, midiBankNumber] : m_pendingMidiBankAssignments)
			addBankAssignment(key.first, key.second, midiBankNumber);

		json->setProperty("midiBankAssignments", bankAssignments);

		auto* tagTypes = new juce::DynamicObject();

		for (const auto& it : m_tags)
		{
			const auto type = it.first;
			const auto& tags = it.second;

			if(tags.empty())
				continue;

			juce::Array<juce::var> tagsArray;
			for (const auto& tag : tags)
				tagsArray.add(juce::String(tag));

			tagTypes->setProperty(juce::String(toString(type)), tagsArray);
		}

		json->setProperty("tags", tagTypes);

		auto* tagColors = new juce::DynamicObject();

		for (const auto& it : m_tagColors)
		{
			const auto type = it.first;
			const auto& tags = it.second;

			if(tags.empty())
				continue;

			auto* colors = new juce::DynamicObject();
			for (const auto& [tag, col] : tags)
				colors->setProperty(juce::String(tag), static_cast<juce::int64>(col));

			tagColors->setProperty(juce::String(toString(type)), colors);
		}

		json->setProperty("tagColors", tagColors);

		auto* patchMods = new juce::DynamicObject();

		for (const auto& it : patchModifications)
		{
			const auto& key = it.first;
			const auto& mods = it.second;

			if (mods->empty())
				continue;

			auto* obj = mods->serialize();

			patchMods->setProperty(juce::String(key.toString()), obj);
		}

		json->setProperty("patches", patchMods);

		return result;
	}

	juce::var DB::createJson(const DataSourceNodePtr& _ds)
	{
		const juce::var result(new juce::DynamicObject());
		const juce::var patchMods(new juce::DynamicObject());

		std::shared_lock lock(m_patchesMutex);

		for (const auto& patch : _ds->patches)
		{
			const auto mods = patch->modifications;

			if(!mods || mods->empty())
				continue;

			patchMods.getDynamicObject()->setProperty(juce::String(PatchKey(*patch).toString(false)), mods->serialize());
		}

		if(!patchMods.getDynamicObject()->getProperties().isEmpty())
			result.getDynamicObject()->setProperty("patches", patchMods);

		return result;
	}

	void DB::applyJson(const juce::var& _ours, const juce::var& _merged)
	{
		const auto toDataSource = [](const std::string& _element)
		{
			const auto var = juce::JSON::fromString(_element);
			DataSource ds;
			ds.type = toSourceType(var["type"].toString().toStdString());
			ds.name = var["name"].toString().toStdString();
			ds.origin = DataSourceOrigin::Manual;
			return ds;
		};

		// data sources first, the patches of one that is added here get their modifications below
		{
			const auto ours = getElements(_ours["datasources"]);
			const auto merged = getElements(_merged["datasources"]);

			for (const auto& e : ours)
			{
				if(merged.find(e) != merged.end())
					continue;

				const auto ds = toDataSource(e);
				m_queuedDataSources.erase(ds);
				removeDataSourceNow(ds);
			}

			for (const auto& e : merged)
			{
				if(ours.find(e) != ours.end())
					continue;

				const auto ds = toDataSource(e);

				if(ds.type != SourceType::Invalid && !ds.name.empty())
					addDataSource(std::make_shared<DataSourceNode>(ds));
			}
		}

		{
			std::unique_lock lock(m_patchesMutex);

			const auto& oursTags = _ours["tags"];
			const auto& mergedTags = _merged["tags"];

			for (const auto& name : getPropertyNames(oursTags, mergedTags))
			{
				const auto type = toTagType(name);
				const juce::Identifier id{juce::String(name)};

				const auto ours = getElements(oursTags[id]);
				const auto merged = getElements(mergedTags[id]);

				for (const auto& e : ours)
				{
					if(merged.find(e) == merged.end())
						internalRemoveTag(type, juce::JSON::fromString(e).toString().toStdString());
				}

				for (const auto& e : merged)
				{
					if(ours.find(e) == ours.end())
						internalAddTag(type, juce::JSON::fromString(e).toString().toStdString());
				}
			}

			const auto& oursColors = _ours["tagColors"];
			const auto& mergedColors = _merged["tagColors"];

			for (const auto& name : getPropertyNames(oursColors, mergedColors))
			{
				const juce::Identifier id{juce::String(name)};

				const auto& ours = oursColors[id];
				const auto& merged = mergedColors[id];

				if(juce::JSON::toString(ours, true) == juce::JSON::toString(merged, true))
					continue;

				const auto type = toTagType(name);
				auto& colors = m_tagColors[type];

				for (const auto& tag : getPropertyNames(ours, merged))
				{
					const auto col = static_cast<juce::int64>(merged[juce::Identifier(juce::String(tag))]);

					if(col != g_invalidColor && col >= std::numeric_limits<Color>::min() && col <= std::numeric_limits<Color>::max())
						colors[tag] = static_cast<Color>(col);
					else
						colors.erase(tag);
				}

				std::unique_lock lockUi(m_uiMutex);
				m_dirty.tags.insert(type);
			}
		}

		applyPatchModifications(_ours["patches"], _merged["patches"], nullptr);

		const auto ours = getElements(_ours["midiBankAssignments"]);
		const auto merged = getElements(_merged["midiBankAssignments"]);

		if(ours == merged)
			return;

		std::unique_lock lockDs(m_dataSourcesMutex);

		const auto parse = [](const std::string& _element, MidiBankKey& _key, uint32_t& _midiBankNumber)
		{
			const auto var = juce::JSON::fromString(_element);
			DataSource key;
			key.type = toSourceType(var["type"].toString().toStdString());
			key.name = var["name"].toString().toStdString();
			key.bank = static_cast<uint32_t>(static_cast<int>(var["bank"]));
			_key = {key, var["rom"].toString().toStdString()};
			_midiBankNumber = static_cast<uint32_t>(static_cast<int>(var["midiBankNumber"]));
		};

		// the data source an assignment is for, if it is there, see loadJson()
		const auto find = [this](const MidiBankKey& _key) -> DataSourceNodePtr
		{
			const auto it = m_dataSources.find(_key.first);
			if(it == m_dataSources.end() || (!_key.second.empty() && _key.second != it->second->romName))
				return {};
			return it->second;
		};

		for (const auto& e : ours)
		{
			if(merged.find(e) != merged.end())
				continue;

			MidiBankKey key;
			uint32_t midiBankNumber;
			parse(e, key, midiBankNumber);

			if(const auto ds = find(key))
			{
				if(ds->midiBankNumber == midiBankNumber)
					ds->midiBankNumber = g_invalidMidiBankNumber;
			}
			else
			{
				const auto it = m_pendingMidiBankAssignments.find(key);
				if(it != m_pendingMidiBankAssignments.end() && it->second == midiBankNumber)
					m_pendingMidiBankAssignments.erase(it);
			}
		}

		for (const auto& e : merged)
		{
			if(ours.find(e) != ours.end())
				continue;

			MidiBankKey key;
			uint32_t midiBankNumber;
			parse(e, key, midiBankNumber);

			if(midiBankNumber >= g_midiBankNumberCount)
				continue;

			if(const auto ds = find(key))
				ds->midiBankNumber = midiBankNumber;
			else
				m_pendingMidiBankAssignments[key] = midiBankNumber;
		}

		std::unique_lock lockUi(m_uiMutex);
		m_dirty.dataSources = true;
	}

	void DB::applyPatchModifications(const juce::var& _ours, const juce::var& _merged, const DataSourceNodePtr& _ds)
	{
		std::vector<PatchPtr> changed;

		{
			std::shared_lock lockDs(m_dataSourcesMutex);
			std::unique_lock lockP(m_patchesMutex);

			for (const auto& name : getPropertyNames(_ours, _merged))
			{
				const juce::Identifier id{juce::String(name)};
				const auto& merged = _merged[id];

				if(juce::JSON::toString(_ours[id], true) == juce::JSON::toString(merged, true))
					continue;

				auto key = PatchKey::fromString(name, _ds);

				if(!key.isValid())
					continue;

				PatchModificationsPtr mods;

				if(merged.isObject())
				{
					mods = std::make_shared<PatchModifications>();
					mods->deserialize(merged);
					if(mods->empty())
						mods.reset();
				}

				auto ds = _ds;

				if(!ds)
				{
					const auto it = m_dataSources.find(*key.source);
					if(it != m_dataSources.end())
						ds = it->second;
				}

				if(const auto patch = ds ? ds->getPatch(key) : PatchPtr())
				{
					if(mods)
						assign(patch, mods);
					else
						patch->modifications.reset();

					changed.push_back(patch);
				}
				else
				{
					// a patch that is not there keeps them until it is, see indexPatches()
					m_patchModifications.erase(key);
					if(mods)
						m_patchModifications.insert({key, mods});
				}
			}

			if(!changed.empty())
				updateSearches(changed);
		}

		if(!changed.empty())
			markSearchesDirty(changed);
	}

	void DB::syncFileJson(const DataSourceNodePtr& _ds, const bool _othersWrote, bool& _wrote, std::set<DataSourceNodePtr>& _modificationsInGlobalJson)
	{
		const auto file = getJsonFile(*_ds);
		const auto path = file.getFullPathName().toStdString();

		// A file in a folder that cannot be written. Its modifications go into the global json, as they did before
		// a file could be merged
		if(m_unwritableJsonFiles.find(path) != m_unwritableJsonFiles.end())
		{
			_modificationsInGlobalJson.insert(_ds);
			return;
		}

		// none loaded, there is nothing to tell what its json is for
		if(_ds->patches.empty())
			return;

		const auto ours = flattenJson(createJson(_ds));

		const auto itBase = m_fileJsonBases.find(path);
		const auto base = itBase != m_fileJsonBases.end() ? itBase->second : FlatJson();

		auto theirs = base;

		if(_othersWrote)
		{
			juce::var json;
			if(!file.existsAsFile())
				theirs.clear();
			else if(juce::JSON::parse(file.loadFileAsString(), json).wasOk())
				theirs = flattenJson(json);
		}

		const auto merged = theirs == base ? ours : merge(base, ours, theirs);

		if(merged != theirs)
		{
			const auto json = unflattenJson(merged);

			if(merged.empty() ? !deleteFile(file) : !saveJson(file, json.getDynamicObject()))
			{
				m_unwritableJsonFiles.insert(path);
				_modificationsInGlobalJson.insert(_ds);
				return;
			}

			_wrote = true;
		}

		if(merged != ours)
			applyPatchModifications(unflattenJson(ours)["patches"], unflattenJson(merged)["patches"], _ds);

		m_fileJsonBases[path] = merged;
	}

	void DB::syncUserBank(const DataSourceNodePtr& _ds, const bool _othersWrote, bool& _wrote)
	{
		const auto path = getLocalStorageFile(*_ds).getFullPathName().toStdString();

		std::vector<PatchPtr> ours;
		{
			std::shared_lock lock(m_patchesMutex);
			ours.assign(_ds->patches.begin(), _ds->patches.end());
		}
		DataSource::sortByProgram(ours);

		const auto oursEntries = getUserBankEntries(ours);

		const auto itBase = m_userBankBases.find(path);
		const auto base = itBase != m_userBankBases.end() ? itBase->second : std::vector<std::string>();

		std::vector<PatchPtr> theirs;
		auto theirsEntries = base;

		if(_othersWrote)
		{
			theirs = readPatches(_ds);
			theirsEntries = getUserBankEntries(theirs);
		}

		if(theirsEntries == base)
		{
			if(oursEntries != base)
			{
				if(!writeUserBank(_ds, ours))
					return;
				_wrote = true;
			}
			m_userBankBases[path] = oursEntries;
			return;
		}

		if(oursEntries == base)
		{
			// only the other instance changed it
			replacePatches(_ds, theirs);
			m_userBankBases[path] = theirsEntries;
			return;
		}

		// Both changed it: the patches of the other one, without those that this one removed, and the ones that it
		// added. A patch that this one changed counts as removed and added, it goes to the end
		std::map<std::string, int> ourChanges;	// > 0: removed, < 0: added
		for (const auto& e : base)
			++ourChanges[e];
		for (const auto& e : oursEntries)
			--ourChanges[e];

		std::vector<PatchPtr> merged;

		for (size_t i=0; i<theirs.size(); ++i)
		{
			auto& c = ourChanges[theirsEntries[i]];
			if(c > 0)
				--c;
			else
				merged.push_back(theirs[i]);
		}

		for (size_t i=0; i<ours.size(); ++i)
		{
			auto& c = ourChanges[oursEntries[i]];
			if(c >= 0)
				continue;
			++c;
			merged.push_back(ours[i]);
		}

		if(!writeUserBank(_ds, merged))
			return;

		_wrote = true;

		const auto patches = readPatches(_ds);
		replacePatches(_ds, patches);
		m_userBankBases[path] = getUserBankEntries(patches);
	}

	bool DB::writeUserBank(const DataSourceNodePtr& _ds, const std::vector<PatchPtr>& _patches)
	{
		const auto file = getLocalStorageFile(*_ds);
		const auto jsonFile = getJsonFile(*_ds);

		if(_patches.empty())
			return deleteFile(file) && deleteFile(jsonFile);

		const juce::var json(new juce::DynamicObject());
		const juce::var patchMods(new juce::DynamicObject());

		{
			std::shared_lock lock(m_patchesMutex);

			if(!writePatchesToFile(file, _patches))
				return false;

			for (size_t i=0; i<_patches.size(); ++i)
			{
				const auto& patch = _patches[i];
				const auto mods = patch->modifications;

				if(!mods || mods->empty())
					continue;

				// the program number of a patch is its position in the file when the bank is read
				PatchKey key;
				key.source = _ds;
				key.hash = patch->hash;
				key.program = static_cast<uint32_t>(i);

				patchMods.getDynamicObject()->setProperty(juce::String(key.toString(false)), mods->serialize());
			}
		}

		if(patchMods.getDynamicObject()->getProperties().isEmpty())
			return deleteFile(jsonFile);

		json.getDynamicObject()->setProperty("patches", patchMods);

		return saveJson(jsonFile, json.getDynamicObject());
	}

	std::vector<std::string> DB::getUserBankEntries(const std::vector<PatchPtr>& _patches) const
	{
		// a patch of a user bank is its data and its modifications, see syncUserBank()
		std::shared_lock lock(m_patchesMutex);

		std::vector<std::string> entries;
		entries.reserve(_patches.size());

		for (const auto& patch : _patches)
		{
			std::string entry(patch->sysex.begin(), patch->sysex.end());
			entry += '\0';

			if(const auto mods = patch->modifications)
				entry += toCanonicalString(juce::var(mods->serialize()));

			entries.push_back(std::move(entry));
		}

		return entries;
	}

	juce::File DB::getJsonFile(const DataSource& _ds) const
	{
		if(_ds.type == SourceType::LocalStorage)
			return {getLocalStorageFile(_ds).getFullPathName() + ".json"};
		if(_ds.type == SourceType::File)
			return {_ds.name + ".json"};
		return {};
	}

	bool DB::saveJson(const juce::File& _target, juce::DynamicObject* _src)
	{
		const auto tempFile = getTempFile(_target);
		const auto jsonText = juce::JSON::toString(juce::var(_src), false);
		if (!tempFile.replaceWithText(jsonText))
		{
			pushError("Failed to write data to file:\n" + tempFile.getFullPathName().toStdString());
			return false;
		}
		if (!moveFileWithRetry(tempFile, _target))
		{
			pushError("Failed to move\n" + tempFile.getFullPathName().toStdString() + "\nto\n" + _target.getFullPathName().toStdString());
			deleteFile(tempFile);
			return false;
		}
		return true;
	}

	juce::File DB::getLocalStorageFile(const DataSource& _ds) const
	{
		const auto filename = createValidFilename(_ds.name);

		return m_settingsDir.getChildFile(filename + ".syx");
	}

	void DB::pushError(std::string _string)
	{
		std::unique_lock lockUi(m_uiMutex);
		m_dirty.errors.emplace_back(std::move(_string));
	}

	juce::File DB::getTempFile(const juce::File& _target) const
	{
		const auto suffix = juce::String::toHexString(reinterpret_cast<uintptr_t>(this));
		return juce::File(_target.getFullPathName() + "_tmp_" + suffix);
	}

	bool DB::moveFileWithRetry(const juce::File& _src, const juce::File& _dst)
	{
		// Another plugin instance in the same process may have the target file
		// open for reading. Retry a few times with a short delay.
		constexpr int maxRetries = 10;
		constexpr int retryDelayMs = 50;

		for (int i = 0; i < maxRetries; ++i)
		{
			if (_src.moveFileTo(_dst))
				return true;

			if (i < maxRetries - 1)
				std::this_thread::sleep_for(std::chrono::milliseconds(retryDelayMs));
		}
		return false;
	}

	bool DB::loadCache()
	{
		m_cacheDirty = true;

		const auto cacheFile = getCacheFile();
		const auto jsonFile = getJsonFile();

		std::vector<uint8_t> data;
		std::string jsonText;

		{
			// the cache and the json, not while another instance writes them, see saveJson()
			const baseLib::FileLock lock(getLockFile().getFullPathName().toStdString(), g_lockTimeoutMs);

			if(!cacheFile.existsAsFile())
				return false;

			if(!baseLib::filesystem::readFile(data, cacheFile.getFullPathName().toStdString()))
				return false;

			if(jsonFile.existsAsFile())
				jsonText = jsonFile.loadFileAsString().toStdString();
		}

		try
		{
			baseLib::BinaryStream inStream(data);

			auto stream = inStream.tryReadChunk(chunks::g_patchManager, chunkVersions::g_patchManager);

			if(!stream)
				return false;

			std::unique_lock lockDS(m_dataSourcesMutex);
			std::unique_lock lockP(m_patchesMutex);

			std::map<DataSource, DataSourceNodePtr> resultDataSources;
			std::unordered_map<TagType, std::set<Tag>> resultTags;
			std::unordered_map<TagType, std::unordered_map<Tag, uint32_t>> resultTagColors;
			std::map<PatchKey, PatchModificationsPtr> resultPatchModifications;
			std::vector<DataSourceNodePtr> romDataSources;

			if(auto s = stream.tryReadChunk(chunks::g_patchManagerDataSources, 1))
			{
				const auto numDatasources = s.read<uint32_t>();

				std::vector<DataSource> dataSources;
				dataSources.reserve(numDatasources);

				for(uint32_t i=0; i<numDatasources; ++i)
				{
					DataSource& ds = dataSources.emplace_back();
					if(!ds.read(s))
						return false;
				}

				// read tree information
				std::map<uint32_t, uint32_t> childToParentMap;
				const auto childToParentCount = s.read<uint32_t>();
				for(uint32_t i=0; i<childToParentCount; ++i)
				{
					const auto child = s.read<uint32_t>();
					const auto parent = s.read<uint32_t>();
					childToParentMap.insert({child, parent});
				}

				std::vector<DataSourceNodePtr> nodes;
				nodes.resize(dataSources.size());

				std::set<uint32_t> parents;
				for (const auto& it : childToParentMap)
					parents.insert(it.second);

				// create root nodes first
				for(uint32_t i=0; i<dataSources.size(); ++i)
				{
					if(childToParentMap.find(i) != childToParentMap.end())
						continue;

					const auto& ds = dataSources[i];
					const auto node = std::make_shared<DataSourceNode>(ds);

					// ROM banks are registered by the plugin again, see below. A parent is kept, its children need it
					if(ds.type == SourceType::Rom && parents.find(i) == parents.end())
					{
						romDataSources.push_back(node);
						continue;
					}

					nodes[i] = node;
					resultDataSources.insert({ds, node});
				}

				// now iteratively create children until there are none left
				while(!childToParentMap.empty())
				{
					for(auto it = childToParentMap.begin(); it != childToParentMap.end();)
					{
						const auto childId = it->first;
						const auto parentId = it->second;

						const auto& parent = nodes[parentId];
						if(!parent)
						{
							++it;
							continue;
						}

						const auto& ds = dataSources[childId];
						const auto node = std::make_shared<DataSourceNode>(ds);
						node->setParent(parent);
						nodes[childId] = node;
						resultDataSources.insert({ds, node});

						it = childToParentMap.erase(it);
					}
				}

				// now as we have the datasources created as nodes, patches need to know the datasource nodes they are part of
				for (const auto& it : resultDataSources)
				{
					for(auto& patch : it.second->patches)
						patch->source = it.second->weak_from_this();
				}
			}
			else
				return false;

			if(auto s = stream.tryReadChunk(chunks::g_patchManagerTags, 1))
			{
				const auto tagTypeCount = s.read<uint32_t>();

				for(uint32_t i=0; i<tagTypeCount; ++i)
				{
					const auto tagType = static_cast<TagType>(s.read<uint8_t>());
					const auto tagCount = s.read<uint32_t>();

					std::set<Tag> tags;
					for(uint32_t t=0; t<tagCount; ++t)
						tags.insert(s.readString());

					resultTags.insert({tagType, tags});
				}
			}
			else
				return false;

			if(auto s = stream.tryReadChunk(chunks::g_patchManagerTagColors, 1))
			{
				const auto tagTypeCount = s.read<uint32_t>();

				for(uint32_t i=0; i<tagTypeCount; ++i)
				{
					const auto tagType = static_cast<TagType>(s.read<uint8_t>());
					std::unordered_map<Tag, Color> tagToColor;

					const auto count = s.read<uint32_t>();
					for(uint32_t c=0; c<count; ++c)
					{
						const auto tag = s.readString();
						const auto color = s.read<Color>();
						tagToColor.insert({tag, color});
					}
					resultTagColors.insert({tagType, tagToColor});
				}
			}
			else
				return false;

			if(auto s = stream.tryReadChunk(chunks::g_patchManagerPatchModifications, 1))
			{
				const auto count = s.read<uint32_t>();

				for(uint32_t i=0; i<count; ++i)
				{
					auto key = PatchKey::fromString(s.readString());

					const auto itDS = resultDataSources.find(*key.source);
					if(itDS != resultDataSources.end())
						key.source = itDS->second;

					auto mods = std::make_shared<PatchModifications>();
					if(!mods->read(s))
						return false;

					resultPatchModifications.insert({key, mods});

					for (const auto& it : resultDataSources)
					{
						for (const auto& patch : it.second->patches)
						{
							if(*patch != key)
								continue;

							assign(patch, mods);
						}
					}
				}
			}
			else
				return false;

			// ROM data version stamp (see getRomDataVersion). Written after the
			// chunks above; absent in older caches, which reads as 0. On
			// mismatch drop the ROM data sources from the restored set - they
			// re-register at startup and rescan with the current decoders.
			uint32_t romDataVersion = 0;
			if(!stream.endOfStream())
			{
				if(auto s = stream.tryReadChunk(chunks::g_patchManagerRomVersion, 1))
					romDataVersion = s.read<uint32_t>();
			}

			// The json that the cache was saved with. Each instance saves a cache when it closes, but another instance
			// may have written the files since this one last read them: such a cache misses what the other one changed,
			// the json is loaded instead (BUG-10626). A cache saved before 2.2.31 has none
			std::string jsonStamp;
			if(!stream.endOfStream())
			{
				if(auto s = stream.tryReadChunk(chunks::g_patchManagerJsonStamp, 1))
					jsonStamp = s.readString();
			}

			if(jsonStamp != getJsonStamp(jsonText))
				return false;

			if(romDataVersion != m_romDataVersion)
			{
				for(auto it = resultDataSources.begin(); it != resultDataSources.end();)
				{
					if(it->first.type == SourceType::Rom)
						it = resultDataSources.erase(it);
					else
						++it;
				}
			}

			m_dataSources = resultDataSources;
			m_tags = resultTags;
			m_tagColors = resultTagColors;
			m_patchModifications = resultPatchModifications;

			// what this instance read, the base of saveJson()
			m_jsonText = jsonText;
			m_jsonBase = flattenJson(juce::JSON::parse(juce::String(jsonText)));

			// ROM banks are not taken from the cache. The plugin registers the banks of the ROM it has loaded on every
			// start, and a cached bank outlives a change of that ROM, another model or another version, or presets
			// built by other code: it keeps offering presets the ROM does not have, and banks the ROM lacks. Keep what
			// the user set instead, so that it comes back when the plugin registers the bank: the tags, favourites and
			// names of its presets as after removing a data source, and its MIDI bank number as one from the json.
			for (const auto& ds : romDataSources)
			{
				for (const auto& patch : ds->patches)
				{
					patch->source = ds->weak_from_this();
					preservePatchModifications(patch);
				}
				ds->patches.clear();

				// a number out of reach of a bank select is dropped, see loadJson
				if (ds->midiBankNumber < g_midiBankNumberCount)
					m_pendingMidiBankAssignments.insert({midiBankKey(*ds), ds->midiBankNumber});
			}

			for (const auto& it: resultDataSources)
			{
				const auto& patches = it.second->patches;
				updateSearches({patches.begin(), patches.end()});
			}

			{
				std::unique_lock lockUi(m_uiMutex);

				m_dirty.dataSources = true;
				m_dirty.patches = true;

				for (const auto& it : m_tags)
					m_dirty.tags.insert(it.first);
			}

			m_cacheDirty = false;

			return true;
		}
		catch(const std::range_error& e)
		{
			LOG("Failed to read patch manager cache, " << e.what());
			return false;
		}
	}

	void DB::saveCache()
	{
		const auto cacheFile = getCacheFile();

		baseLib::BinaryStream outStream;
		{
			std::shared_lock lockDS(m_dataSourcesMutex);
			std::shared_lock lockP(m_patchesMutex);

			baseLib::ChunkWriter cw(outStream, chunks::g_patchManager, chunkVersions::g_patchManager);
			{
				baseLib::ChunkWriter cwDS(outStream, chunks::g_patchManagerDataSources, 1);

				// a MIDI bank number still waiting for its ROM bank is kept as that bank without presets, which loadCache
				// turns back into a waiting one. Only for ROM banks, loadCache restores any other datasource as it is
				std::vector<DataSource> waitingRomBanks;
				for (const auto& [key, midiBankNumber] : m_pendingMidiBankAssignments)
				{
					if (key.first.type != SourceType::Rom)
						continue;
					waitingRomBanks.push_back(key.first);
					waitingRomBanks.back().romName = key.second;
					waitingRomBanks.back().midiBankNumber = midiBankNumber;
				}

				outStream.write<uint32_t>(static_cast<uint32_t>(m_dataSources.size() + waitingRomBanks.size()));

				// create an id map to save space when writing child->parent dependencies
				std::map<DataSource, uint32_t> idMap;
				uint32_t index = 0;

				// write datasources and create id map
				for (const auto& it : m_dataSources)
				{
					idMap.insert({it.first, index++});

					it.second->write(outStream);
				}

				// behind the others, the child->parent ids below refer to those
				for (const auto& ds : waitingRomBanks)
					ds.write(outStream);

				// create child->parent map
				std::map<uint32_t, uint32_t> childToParent;

				for (const auto& it : m_dataSources)
				{
					const auto& childDS = it.second;
					const auto& parentDS = childDS->getParent();

					if(parentDS)
					{
						const auto idChild = idMap.find(*childDS)->second;
						const auto idParent = idMap.find(*parentDS)->second;

						childToParent.insert({idChild, idParent});
					}
				}

				// write child->parent dependency tree
				outStream.write<uint32_t>(static_cast<uint32_t>(childToParent.size()));

				for (const auto& it : childToParent)
				{
					outStream.write(it.first);
					outStream.write(it.second);
				}
			}

			{
				// write tags
				baseLib::ChunkWriter cwDS(outStream, chunks::g_patchManagerTags, 1);

				outStream.write(static_cast<uint32_t>(m_tags.size()));

				for (const auto& it : m_tags)
				{
					const auto tagType = it.first;
					const auto& tags = it.second;

					outStream.write(static_cast<uint8_t>(tagType));
					outStream.write(static_cast<uint32_t>(tags.size()));

					for (const auto& tag : tags)
						outStream.write(tag);
				}
			}

			{
				// write tag colors
				baseLib::ChunkWriter cwDS(outStream, chunks::g_patchManagerTagColors, 1);

				outStream.write(static_cast<uint32_t>(m_tagColors.size()));

				for (const auto& it : m_tagColors)
				{
					const auto tagType = it.first;
					const auto& mapStringToColor = it.second;

					outStream.write(static_cast<uint8_t>(tagType));
					outStream.write(static_cast<uint32_t>(mapStringToColor.size()));

					for (const auto& itStringToColor : mapStringToColor)
					{
						outStream.write(itStringToColor.first);
						outStream.write(itStringToColor.second);
					}
				}
			}

			{
				// write patch modifications
				baseLib::ChunkWriter cwDS(outStream, chunks::g_patchManagerPatchModifications, 1);

				outStream.write(static_cast<uint32_t>(m_patchModifications.size()));

				for (const auto& it : m_patchModifications)
				{
					const auto key = it.first;
					const auto mods = it.second;

					outStream.write(key.toString(true));
					mods->write(outStream);
				}
			}

			{
				// write the ROM data version stamp (older readers stop before
				// it, loadCache treats its absence as version 0)
				baseLib::ChunkWriter cwRv(outStream, chunks::g_patchManagerRomVersion, 1);
				outStream.write(m_romDataVersion);
			}

			{
				// the json that this cache goes with, behind the ROM data version, where older readers stop. See loadCache()
				baseLib::ChunkWriter cwJs(outStream, chunks::g_patchManagerJsonStamp, 1);
				outStream.write(getJsonStamp(m_jsonText));
			}
		}

		std::vector<uint8_t> buffer;
		outStream.toVector(buffer);

		cacheFile.replaceWithData(buffer.data(), buffer.size());

		m_cacheDirty = false;
	}

	juce::File DB::getCacheFile() const
	{
		return m_settingsDir.getChildFile(g_fileNameCache);
	}

	juce::File DB::getJsonFile() const
	{
		return m_settingsDir.getChildFile(g_filenameJson);
	}

	juce::File DB::getLockFile() const
	{
		return m_settingsDir.getChildFile(g_filenameLock);
	}
}
