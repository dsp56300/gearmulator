#include "datasourceTreeNode.h"

#include "patchmanagerUiRml.h"
#include "baseLib/filesystem.h"

#include "jucePluginEditorLib/pluginEditor.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "jucePluginEditorLib/patchmanager/savepatchdesc.h"

#include "jucePluginLib/filetype.h"

#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlMenu.h"

#include "juceUiLib/messageBox.h"

namespace jucePluginEditorLib::patchManagerRml
{
	namespace
	{
		std::string getDataSourceTitle(const pluginLib::patchDB::DataSource& _ds)
		{
			switch (_ds.type)
			{
			case pluginLib::patchDB::SourceType::Invalid:
			case pluginLib::patchDB::SourceType::Count:
				return {};
			case pluginLib::patchDB::SourceType::Rom:
			case pluginLib::patchDB::SourceType::LocalStorage:
				return _ds.name;
			case pluginLib::patchDB::SourceType::File:
			case pluginLib::patchDB::SourceType::Folder:
				{
					auto n = _ds.name;
					const auto idxA = n.find_first_of("\\/");
					const auto idxB = n.find_last_of("\\/");
					if(idxA != std::string::npos && idxB != std::string::npos && (idxB - idxA) > 1)
					{
						return n.substr(0, idxA+1) + ".." + n.substr(idxB);
					}
					return n;
				}
			default:
				assert(false);
				return"invalid";
			}
		}

		std::string getDataSourceNodeTitle(const pluginLib::patchDB::DataSourceNodePtr& _ds)
		{
			if (_ds->origin == pluginLib::patchDB::DataSourceOrigin::Manual)
				return getDataSourceTitle(*_ds);

			// only a file or folder name is a path, a ROM bank may have a slash in its name
			if (_ds->type != pluginLib::patchDB::SourceType::File && _ds->type != pluginLib::patchDB::SourceType::Folder)
				return getDataSourceTitle(*_ds);

			auto t = getDataSourceTitle(*_ds);
			const auto pos = t.find_last_of("\\/");
			if (pos != std::string::npos)
				return t.substr(pos + 1);
			return t;
		}

		std::string getDataSourceDisplayName(const pluginLib::patchDB::DataSourceNodePtr& _ds)
		{
			auto name = getDataSourceNodeTitle(_ds);
			if (_ds->midiBankNumber != pluginLib::patchDB::g_invalidMidiBankNumber)
				name += " [Bank " + std::to_string(_ds->midiBankNumber) + "]";
			return name;
		}
	}

	std::string DatasourceNode::getText() const
	{
		return m_ds ? getDataSourceDisplayName(m_ds) : std::string();
	}

	uint32_t DatasourceNode::getMidiBankNumber() const
	{
		return m_ds ? m_ds->midiBankNumber : pluginLib::patchDB::g_invalidMidiBankNumber;
	}

	void DatasourceNode::refresh()
	{
		auto* elem = dynamic_cast<DatasourceTreeElem*>(getElement());
		if (elem)
			elem->setName(getDataSourceDisplayName(m_ds));
	}

	DatasourceTreeElem::DatasourceTreeElem(Tree& _tree, Rml::CoreInstance& _coreInstance, const Rml::String& _tag) : TreeElem(_tree, _coreInstance, _tag)
	{
	}

	void DatasourceTreeElem::setNode(const juceRmlUi::TreeNodePtr& _node)
	{
		TreeElem::setNode(_node);

		auto* item = dynamic_cast<DatasourceNode*>(_node.get());
		if (!item)
			return;

		m_dataSource = item->getDatasource();
		if (!m_dataSource)
			return;

		setName(getDataSourceDisplayName(m_dataSource));

		pluginLib::patchDB::SearchRequest sr;
		sr.sourceNode = m_dataSource;
		search(std::move(sr));
	}

	void DatasourceTreeElem::openContextMenu(const Rml::Event& _event)
	{
		TreeElem::openContextMenu(_event);

		juceRmlUi::Menu menu;

		menu.addEntry("Refresh", [this]
		{
			getDB().refreshDataSource(m_dataSource);
		});

		if (m_dataSource->type == pluginLib::patchDB::SourceType::File || m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage)
		{
			menu.addEntry("Send to MIDI Output", getDB().hasMidiOutput(), false, [this]
			{
				if (getDB().sendDataSourceToMidiOutput(m_dataSource))
					return;

				genericUI::MessageBox::showOk(genericUI::MessageBox::Icon::Warning,
					"Patch Manager",
					"Could not start the bank transfer. Check that the MIDI output is open, the previous transfer has finished, and the selection contains valid SysEx.");
			});
		}

		if(m_dataSource->type == pluginLib::patchDB::SourceType::File || 
			m_dataSource->type == pluginLib::patchDB::SourceType::Folder ||
			m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage)
		{
			menu.addEntry("Remove", [this]
			{
				getDB().removeDataSource(*m_dataSource);
			});
			menu.addEntry("Reveal in File Browser", [this]
			{
				if(m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage)
				{
					const auto file = getDB().getLocalStorageFile(*m_dataSource);
					if (file.existsAsFile())
						file.revealToUser();
					else
						file.getParentDirectory().revealToUser();
				}
				else
				{
					juce::File(m_dataSource->name).revealToUser();
				}
			});
		}
		if(m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage)
		{
			menu.addEntry("Delete", [this]
			{
				genericUI::MessageBox::showYesNo(genericUI::MessageBox::Icon::Warning, 
					"Patch Manager", 
					"Are you sure that you want to delete your user bank named '" + m_dataSource->name + "'?",
					[this](const genericUI::MessageBox::Result _result)
					{
						if (_result == genericUI::MessageBox::Result::Yes)
						{
							getDB().removeDataSource(*m_dataSource);
						}
					});
			});
		}
		if(m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage)
		{
			menu.addEntry("Rename...", [this]
			{
				new juceRmlUi::InplaceEditor(this, m_dataSource->name,
				[this](const std::string& _newName)
				{
					getDB().renameDataSource(m_dataSource, _newName);
				});
			});

			menu.addSubMenu("Export...", getPatchManager().getEditor().createExportFileTypeMenu([this](const pluginLib::FileType& _fileType)
			{
				const auto s = getDB().getSearch(getSearchHandle());
				if(s)
				{
					std::vector<pluginLib::patchDB::PatchPtr> patches(s->results.begin(), s->results.end());
					getDB().exportPresets(std::move(patches), _fileType);
				}
			}));
		}

		if(m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage)
		{
			const auto clipboardPatches = getDB().getPatchesFromClipboard();

			if(!clipboardPatches.empty())
			{
				menu.addSeparator();
				menu.addEntry("Paste from Clipboard", [this, clipboardPatches]
				{
					getDB().copyPatchesToLocalStorage(m_dataSource, clipboardPatches, -1);
				});
			}
		}

		// MIDI Bank assignment
		{
			menu.addSeparator();

			const auto currentBank = m_dataSource->midiBankNumber;
			const bool hasBank = currentBank != pluginLib::patchDB::g_invalidMidiBankNumber;

			if (hasBank)
			{
				menu.addEntry("Clear MIDI Bank (Bank " + std::to_string(currentBank) + ")", [this]
				{
					getDB().clearDataSourceMidiBankNumber(m_dataSource);
				});
			}

			menu.addEntry(hasBank ? "Change MIDI Bank..." : "Assign MIDI Bank...", [this]
			{
				const auto current = m_dataSource->midiBankNumber;
				const auto initialValue = current != pluginLib::patchDB::g_invalidMidiBankNumber ? std::to_string(current) : std::string();

				new juceRmlUi::InplaceEditor(this, initialValue,
					[this](const std::string& _value)
					{
						try
						{
							const auto bank = static_cast<uint32_t>(std::stoul(_value));
							getDB().setDataSourceMidiBankNumber(m_dataSource, bank);
						}
						catch (...) {}
					});
			});
		}

		menu.runModal(this, juceRmlUi::helper::getMousePos(_event));
	}

	std::unique_ptr<juceRmlUi::DragData> DatasourceTreeElem::createDragData()
	{
		if (!m_dataSource || m_dataSource->patches.empty())
			return {};

		std::vector<pluginLib::patchDB::PatchPtr> patchesVec{ m_dataSource->patches.begin(), m_dataSource->patches.end() };
		pluginLib::patchDB::DataSource::sortByProgram(patchesVec);
		uint32_t i = 0;
		std::map<uint32_t, pluginLib::patchDB::PatchPtr> patchesMap;
		for (const auto& patch : patchesVec)
			patchesMap.insert({ i++, patch });

		return std::make_unique<patchManager::SavePatchDesc>(getPatchManager().getEditor(), std::move(patchesMap), baseLib::filesystem::getFilenameWithoutPath(m_dataSource->name));
	}

	bool DatasourceTreeElem::canDropFiles(const Rml::Event& _event, const std::vector<std::string>& _files)
	{
		return m_dataSource && m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage;
	}

	bool DatasourceTreeElem::canDropPatchList(const Rml::Event& _event, const Rml::Element* _source, const std::vector<pluginLib::patchDB::PatchPtr>& _patches) const
	{
		return m_dataSource && m_dataSource->type == pluginLib::patchDB::SourceType::LocalStorage;
	}

	void DatasourceTreeElem::dropPatches(const Rml::Event& _event, const patchManager::SavePatchDesc* _data, const std::vector<pluginLib::patchDB::PatchPtr>& _patches)
	{
		if (m_dataSource->type != pluginLib::patchDB::SourceType::LocalStorage)
			return;

		if (juceRmlUi::helper::getKeyModShift(_event))
		{
			ListModel::showDeleteConfirmationMessageBox([this, _patches](const genericUI::MessageBox::Result _result)
			{
				if (_result == genericUI::MessageBox::Result::Yes)
				{
					getDB().removePatches(m_dataSource, _patches);
				}
			});
		}
		else
		{
			const int part = _data ? _data->getPart() : -1;

			getDB().copyPatchesToLocalStorage(m_dataSource, _patches, part);
		}		
	}
}
