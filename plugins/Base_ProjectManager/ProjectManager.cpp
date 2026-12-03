#include <QDir>
#include <QMap>
#include "ProjectManager.h"
#include "ProjectTreeIcons.h"
#include "ProjectArchiveDialog.h"

#include <PublicVariables.h>
#include <ProjectLengthUnit.h>
#include <ProjectOpenState.h>
#include <ProjectHistory.h>
#include <QScopedValueRollback>
#include <QTimer>
#include <core/ProjectLoadTiming.h>
#include <QElapsedTimer>

#include <services/GlobalParameterService.h>
#include <services/MaterialManagerService.h>
#include <services/MeshModuleControllerService.h>
#include <services/PhysicalFieldService.h>
#include <services/PostProcessingService.h>
#include <services/PreProcessingService.h>
#include <services/VisualWidgetService.h>

#include <services/SolverService.h>

#include <QBrush>
#include <QFile>
#include <QSaveFile>
#include <QEvent>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QIcon>
#include <QList>
#include <QMessageBox>
#include <QPair>
#include <QSet>
#include <QSignalBlocker>
#include <QVariant>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QApplication>
#include <QMainWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QDialog>
#include <QFontMetrics>
#include <QColor>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QSizePolicy>
#include <QStyle>
#include <QVBoxLayout>
#include <QScopeGuard>
#include <QDirIterator>
#include <QUuid>
#include <QRegularExpression>
#include <QThreadPool>
#include <QFileInfo>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <limits>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(Q_OS_UNIX)
#include <signal.h>
#include <cerrno>
#endif

namespace
{
	using ManifestGlobalSpec = QPair<QString, QString>; // key, owner

	const QList<ManifestGlobalSpec>& manifestGlobalSpecs()
	{
		static const QList<ManifestGlobalSpec> specs = {
			{QString::fromLatin1(PublicConstants::kMeshDimension), QStringLiteral("mesh")},
            {ProjectLengthUnit::key(), QStringLiteral("project")},
            {ProjectLengthUnit::systemVersionKey(), QStringLiteral("project")}
		};
		return specs;
	}

    QString oldMeshUnit(const QString& projectDirectory) {
        QFile f(QDir(projectDirectory).filePath(
            QString::fromLatin1(PublicConstants::kMeshProjectFileName)));
        if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("unknown");
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject()) return QStringLiteral("unknown");
        const auto unit = doc.object().value(QStringLiteral("global_meshing"))
            .toObject().value(QStringLiteral("cad_length_unit")).toString();
        return ProjectLengthUnit::normalize(unit);
    }

	QString manifestGlobalOwner(const QString& key)
	{
		for (const auto& spec : manifestGlobalSpecs())
		{
			if (spec.first == key)
				return spec.second;
		}
		return {};
	}

	bool validateManifestGlobalOwners(QString* errorMessage)
	{
		auto& variables = PublicVariables::instance();
		for (const auto& spec : manifestGlobalSpecs())
		{
			const QString currentOwner = variables.ownerOf(spec.first);
			if (currentOwner.isEmpty() || currentOwner == spec.second ||
				currentOwner == QStringLiteral("project_dir"))
			{
				continue;
			}

			if (errorMessage)
			{
				*errorMessage = QStringLiteral("Manifest key '%1' is owned by '%2', expected '%3'.")
					.arg(spec.first, currentOwner, spec.second);
			}
			return false;
		}
		return true;
	}

	bool validateProjectDirectoryOwner(QString* errorMessage)
	{
		const QString key = QString::fromLatin1(PublicConstants::kProjectDirectoryKey);
		const QString owner = PublicVariables::instance().ownerOf(key);
		if (owner.isEmpty() || owner == QStringLiteral("project_dir"))
			return true;

		if (errorMessage)
		{
			*errorMessage = QStringLiteral("Project directory key is owned by '%1'.")
				.arg(owner);
		}
		return false;
	}

	bool applyManifestGlobals(const QVariantMap& values, QString* errorMessage)
	{
		if (!validateManifestGlobalOwners(errorMessage))
			return false;

		auto& variables = PublicVariables::instance();
		for (const auto& spec : manifestGlobalSpecs())
		{
			QString currentOwner = variables.ownerOf(spec.first);
			// Older builds registered manifest values as project_dir. Migrate only
			// that known legacy owner; never take a key from an unrelated module.
			if (currentOwner == QStringLiteral("project_dir") && currentOwner != spec.second)
			{
				if (!variables.remove(spec.first, currentOwner))
				{
					if (errorMessage)
						*errorMessage = QStringLiteral("Could not migrate manifest key '%1'.")
							.arg(spec.first);
					return false;
				}
				currentOwner.clear();
			}

			if (!values.contains(spec.first))
			{
				// GlobalValues is a complete project snapshot. A key omitted by the
				// new project must not retain the previous project's value.
				if (currentOwner == spec.second && !variables.remove(spec.first, spec.second))
				{
					if (errorMessage)
						*errorMessage = QStringLiteral("Could not clear manifest key '%1'.")
							.arg(spec.first);
					return false;
				}
				continue;
			}

			if (!variables.set(spec.first, values.value(spec.first), spec.second))
			{
				if (errorMessage)
					*errorMessage = QStringLiteral("Could not apply manifest key '%1'.")
						.arg(spec.first);
				return false;
			}
		}
		return true;
	}

	bool preflightManifestGlobalCommit(const QVariantMap& values, QString* errorMessage)
	{
		if (!validateManifestGlobalOwners(errorMessage))
			return false;

		auto& variables = PublicVariables::instance();
		for (const auto& spec : manifestGlobalSpecs())
		{
			const QString owner = variables.ownerOf(spec.first);
			if (owner == spec.second && values.contains(spec.first))
				continue;
			if (owner == spec.second && !values.contains(spec.first))
				continue; // remove(spec.first, spec.second) is valid.
			if (owner == QStringLiteral("project_dir"))
				continue; // known legacy owner can be migrated.
			if (owner.isEmpty())
				continue; // set(..., spec.second) can register the key.
			if (errorMessage)
				*errorMessage = QStringLiteral("Manifest key '%1' cannot be committed.").arg(spec.first);
			return false;
		}
		return true;
	}

    // All cache mutations share one lock to prevent simultaneous on-open,
    // periodic and shutdown cleanup from racing on the same directory.
    QMutex& meshCacheCleanupMutex()
    {
        static QMutex mutex;
        return mutex;
    }

    // Only paths published as project directories by this CAE session may be
    // removed at shutdown. Do not scan arbitrary folders on disk.
    QSet<QString>& sessionMeshProjects()
    {
        static QSet<QString> projects;
        return projects;
    }

    bool meshCacheProcessAlive(quint64 pid, const QFileInfo& sessionDir)
    {
        if (!pid) return true;
#ifdef Q_OS_WIN
        if (pid > static_cast<quint64>(std::numeric_limits<DWORD>::max()))
            return true;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                     static_cast<DWORD>(pid));
        if (!process)
            return GetLastError() != ERROR_INVALID_PARAMETER;
        DWORD exitCode = STILL_ACTIVE;
        const BOOL checked = GetExitCodeProcess(process, &exitCode);
        bool alive = !checked || exitCode == STILL_ACTIVE;
        // A Windows PID may be recycled after CAE exits. If today's process
        // started after the cache directory was created, it cannot own it.
        // When filesystem birth time is missing, conservatively keep the dir.
        if (alive && checked) {
            FILETIME created = {}, exited = {}, kernel = {}, user = {};
            const QDateTime birth = sessionDir.birthTime();
            if (birth.isValid() && GetProcessTimes(process, &created, &exited,
                                                  &kernel, &user)) {
                ULARGE_INTEGER stamp = {};
                stamp.LowPart = created.dwLowDateTime;
                stamp.HighPart = created.dwHighDateTime;
                const qint64 processStartMs =
                    static_cast<qint64>(stamp.QuadPart / 10000ULL) - 11644473600000LL;
                if (birth.toUTC().toMSecsSinceEpoch() + 1000 < processStartMs)
                    alive = false;
            }
        }
        CloseHandle(process);
        return alive;
#elif defined(Q_OS_UNIX)
        Q_UNUSED(sessionDir);
        if (pid > static_cast<quint64>(std::numeric_limits<pid_t>::max()))
            return true;
        if (::kill(static_cast<pid_t>(pid), 0) == 0) return true;
        return errno != ESRCH;
#else
        Q_UNUSED(sessionDir);
        return true;
#endif
    }

    QString canonicalMeshCache(const QString& projectDirectory)
    {
        const QFileInfo cache(QDir(projectDirectory).filePath(QStringLiteral(".meshing-cache")));
        return cache.isDir() && !cache.isSymLink() ? cache.canonicalFilePath() : QString();
    }

    bool safeCacheChild(const QString& canonicalCache, const QFileInfo& childInfo)
    {
        if (canonicalCache.isEmpty() || !childInfo.isDir() || childInfo.isSymLink())
            return false;
        const QString child = childInfo.canonicalFilePath();
        return !child.isEmpty() && child.startsWith(canonicalCache + QDir::separator(),
                                                    Qt::CaseInsensitive);
    }

    // Clean only process-owned run-N folders whose owner has exited. A live
    // second CAE instance is never interrupted, even if both open one project.
    void purgeClosedMeshSessions(const QString& projectDirectory)
    {
        QMutexLocker lock(&meshCacheCleanupMutex());
        const QString canonicalCache = canonicalMeshCache(projectDirectory);
        if (canonicalCache.isEmpty()) return;
        const QDir cache(canonicalCache);
        static const QRegularExpression runPattern(QStringLiteral("^run-(\\d+)$"));
        const auto dirs = cache.entryInfoList(QDir::Dirs | QDir::Hidden | QDir::System |
                                              QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QFileInfo& info : dirs) {
            const auto match = runPattern.match(info.fileName());
            if (!match.hasMatch() || !safeCacheChild(canonicalCache, info)) continue;
            bool ok = false;
            const quint64 pid = match.captured(1).toULongLong(&ok);
            if (!ok || !pid || pid == static_cast<quint64>(QCoreApplication::applicationPid()) ||
                meshCacheProcessAlive(pid, info)) continue;
            // A process that has just stopped might still be closing an I/O
            // handle. A fresh folder is also never removed on first sight.
            if (info.lastModified().secsTo(QDateTime::currentDateTime()) < 60)
                continue;
            if (!QDir(info.absoluteFilePath()).removeRecursively())
                qWarning() << "[网格缓存] 旧运行目录未能清理:" << info.absoluteFilePath();
        }
    }

    // QSaveFile may leave e.g. preprocessing.json.cyRySm after a crash. Only
    // remove stale, strictly named temp files if a NEWER committed JSON exists.
    // No geometry, result, or solver input is touched here.
    void purgeStaleProjectSaveTemps(const QString& projectDirectory)
    {
        const QDir root(projectDirectory);
        if (!root.exists()) return;
        static const QRegularExpression namePattern(QStringLiteral(
            "^(?:preprocessing|mesh|material|project-materials|physical_field|solver|"
            "postprocessing|optimization|surrogate_model)\\.json\\.[A-Za-z0-9]{6}$"));
        const auto entries = root.entryInfoList(QDir::Files | QDir::NoDotAndDotDot |
                                                QDir::NoSymLinks);
        for (const QFileInfo& temp : entries) {
            if (!namePattern.match(temp.fileName()).hasMatch()) continue;
            const QString committedName = temp.fileName().left(temp.fileName().lastIndexOf(QLatin1Char('.')));
            const QFileInfo committed(root.filePath(committedName));
            if (!committed.isFile() || committed.size() == 0 ||
                committed.lastModified() < temp.lastModified() ||
                temp.lastModified().secsTo(QDateTime::currentDateTime()) < 3600)
                continue;
            if (!QFile::remove(temp.absoluteFilePath()))
                qWarning() << "[工程缓存] 残留保存临时文件未能清理:" << temp.absoluteFilePath();
        }
    }

    void cleanProjectScratch(const QString& projectDirectory)
    {
        purgeClosedMeshSessions(projectDirectory);
        purgeStaleProjectSaveTemps(projectDirectory);
    }

    // Only called at a clean application shutdown, once mesh workers and
    // modules have stopped. A running CAE's cache is not touched in operation.
    void purgeOwnMeshSession(const QString& projectDirectory)
    {
        QMutexLocker lock(&meshCacheCleanupMutex());
        const QString canonicalCache = canonicalMeshCache(projectDirectory);
        if (canonicalCache.isEmpty()) return;
        const QString childName = QStringLiteral("run-%1").arg(QCoreApplication::applicationPid());
        const QFileInfo info(QDir(canonicalCache).filePath(childName));
        if (!safeCacheChild(canonicalCache, info) || info.fileName() != childName) return;
        if (!QDir(info.absoluteFilePath()).removeRecursively())
            qWarning() << "[网格缓存] 本次运行缓存暂未清理:" << info.absoluteFilePath();
    }

	bool setProjectDirectory(const QString& directory, QString* errorMessage)
	{
		if (PublicVariables::instance().set(PublicConstants::kProjectDirectoryKey,
			directory, QStringLiteral("project_dir")))
		{
            // Perform potentially multi-GB cleanup off the GUI thread.
            // Work directories of the present process are never deleted.
            if (!directory.trimmed().isEmpty()) {
                const QString projectPath = QDir(directory).absolutePath();
                sessionMeshProjects().insert(projectPath);
                QThreadPool::globalInstance()->start([projectPath]() {
                    cleanProjectScratch(projectPath);
                });
            }
			return true;
		}
		if (errorMessage)
			*errorMessage = QStringLiteral("Could not publish the project directory.");
		return false;
	}

	bool validateJsonFile(const QString& directory, const QString& fileName,
		bool required, QString* errorMessage)
	{
		const QString path = QDir(directory).filePath(fileName);
		QFile file(path);
		if (!file.exists())
		{
			if (!required)
				return true;
			if (errorMessage)
				*errorMessage = QStringLiteral("Required project file is missing: '%1'.").arg(path);
			return false;
		}
		if (!file.open(QIODevice::ReadOnly))
		{
			if (errorMessage)
				*errorMessage = QStringLiteral("Could not read '%1': %2")
					.arg(path, file.errorString());
			return false;
		}

		QJsonParseError parseError;
		const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
		if (parseError.error != QJsonParseError::NoError || !document.isObject())
		{
			if (errorMessage)
				*errorMessage = QStringLiteral("Invalid JSON in '%1': %2")
					.arg(path, parseError.errorString());
			return false;
		}
		return true;
	}

	bool validateProjectModuleFiles(const QString& directory, QString* errorMessage)
	{
		if (!validateJsonFile(directory,
			QString::fromLatin1(PublicConstants::kPreProcessingProjectFileName), true,
			errorMessage))
		{
			return false;
		}

		const QStringList optionalFiles = {
			QString::fromLatin1(PublicConstants::kMeshProjectFileName),
			QString::fromLatin1(PublicConstants::kMaterialProjectFileName),
			QString::fromLatin1(PublicConstants::kPhysicalFieldProjectFileName),
			QString::fromLatin1(PublicConstants::kSolverProjectFileName),
			QString::fromLatin1(PublicConstants::kPostProcessingProjectFileName)
		};
		for (const QString& fileName : optionalFiles)
		{
			if (!validateJsonFile(directory, fileName, false, errorMessage))
				return false;
		}
		return true;
	}

	ProjectNode* findNodeRecursive(ProjectNode* node, const QString& uuid)
	{
		if (!node)
		{
			return nullptr;
		}
		QString nodeUuid = node->data(0, ProjectNode::RoleUuid).toString();
		if (nodeUuid.isEmpty())
		{
			nodeUuid = node->getUuid();
		}
		if (nodeUuid == uuid)
		{
			return node;
		}
		for (ProjectNode* child : node->getChildren())
		{
			if (auto* found = findNodeRecursive(child, uuid))
			{
				return found;
			}
		}
		return nullptr;
	}

    // Lightweight project-loading view. The progress bar counts completed
    // loading phases, not elapsed time, so it never invents a percentage.
    class ProjectOpenDialog final : public QDialog
    {
    public:
        explicit ProjectOpenDialog(const QString& projectName, QWidget* parent)
            : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
        {
            setObjectName(QStringLiteral("projectOpenDialog"));
            setWindowModality(Qt::ApplicationModal);
            setAttribute(Qt::WA_TranslucentBackground);
            setFixedWidth(430);

            const QString theme = QApplication::instance()
                ? QApplication::instance()->property("uiTheme").toString() : QString();
            const bool dark = theme.compare(QStringLiteral("dark"), Qt::CaseInsensitive) == 0;
            const QString surface = dark ? QStringLiteral("#252d35") : QStringLiteral("#ffffff");
            const QString border = dark ? QStringLiteral("#465360") : QStringLiteral("#dce4eb");
            const QString foreground = dark ? QStringLiteral("#e7edf2") : QStringLiteral("#253545");
            const QString secondary = dark ? QStringLiteral("#9eadbb") : QStringLiteral("#697b8c");
            const QString track = dark ? QStringLiteral("#3c4752") : QStringLiteral("#e9eff4");
            const QString accent = dark ? QStringLiteral("#61a3d1") : QStringLiteral("#2f7fb1");

            auto* outerLayout = new QVBoxLayout(this);
            outerLayout->setContentsMargins(15, 15, 15, 15);
            outerLayout->setSpacing(0);
            auto* card = new QFrame(this);
            card->setObjectName(QStringLiteral("projectOpenCard"));
            outerLayout->addWidget(card);
            card->setStyleSheet(QStringLiteral(
                "QFrame#projectOpenCard { background:%1; border:1px solid %2; border-radius:11px; }"
                "QLabel { background:transparent; border:none; color:%3; }"
                "QLabel#projectOpenSub, QLabel#projectOpenHint, QLabel#projectOpenStep { color:%4; }"
                "QProgressBar#projectOpenProgress { border:0px; border-radius:3px;"
                " background:%5; height:6px; }"
                "QProgressBar#projectOpenProgress::chunk { border:0px; border-radius:3px; background:%6; }"
            ).arg(surface, border, foreground, secondary, track, accent));

            auto* shadow = new QGraphicsDropShadowEffect(card);
            shadow->setBlurRadius(26);
            shadow->setOffset(0, 5);
            shadow->setColor(QColor(0, 0, 0, dark ? 90 : 38));
            card->setGraphicsEffect(shadow);

            auto* content = new QVBoxLayout(card);
            content->setContentsMargins(22, 17, 22, 16);
            content->setSpacing(7);

            auto* topRow = new QHBoxLayout();
            topRow->setSpacing(9);
            auto* icon = new QLabel(card);
            icon->setFixedSize(22, 24);
            icon->setPixmap(style()->standardIcon(QStyle::SP_DirOpenIcon).pixmap(20, 20));
            topRow->addWidget(icon);
            auto* title = new QLabel(QObject::tr("正在打开工程"), card);
            QFont titleFont = title->font();
            titleFont.setPointSize(11);
            titleFont.setBold(true);
            title->setFont(titleFont);
            topRow->addWidget(title);
            topRow->addStretch();
            m_step = new QLabel(card);
            m_step->setObjectName(QStringLiteral("projectOpenStep"));
            topRow->addWidget(m_step);
            content->addLayout(topRow);

            auto* projectLabel = new QLabel(projectName, card);
            projectLabel->setObjectName(QStringLiteral("projectOpenSub"));
            projectLabel->setTextInteractionFlags(Qt::NoTextInteraction);
            projectLabel->setToolTip(projectName);
            projectLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            projectLabel->setMaximumHeight(22);
            projectLabel->setTextFormat(Qt::PlainText);
            projectLabel->setMinimumWidth(0);
            projectLabel->setWordWrap(false);
            QFontMetrics fm(projectLabel->font());
            projectLabel->setText(fm.elidedText(projectName, Qt::ElideMiddle, 335));
            content->addWidget(projectLabel);
            content->addSpacing(6);

            m_stage = new QLabel(card);
            m_stage->setText(QObject::tr("正在准备加载…"));
            content->addWidget(m_stage);

            m_progress = new QProgressBar(card);
            m_progress->setObjectName(QStringLiteral("projectOpenProgress"));
            m_progress->setRange(0, 5);
            m_progress->setValue(0);
            m_progress->setTextVisible(false);
            m_progress->setFixedHeight(6);
            content->addWidget(m_progress);
            content->addSpacing(2);

            setStage(1, QObject::tr("正在恢复工程…"));
            adjustSize();
        }

        void setStage(int stage, const QString& description)
        {
            // Show number of current phase separately from the completed-phase bar.
            const int bounded = qBound(1, stage, 5);
            m_step->setText(QObject::tr("阶段 %1/5").arg(bounded));
            m_stage->setText(description);
            m_progress->setValue(bounded - 1);
        }

    private:
        QLabel* m_stage = nullptr;
        QLabel* m_step = nullptr;
        QProgressBar* m_progress = nullptr;
    };

} // namespace

ProjectManager::ProjectManager()
{
	ServiceRegistry::instance().registerService<ProjectManagerService>(this);
	m_settingWidget = new SettingWidget;
	m_projectTreeWidget = new ProjectTreeWidget;
	m_uiFrameService = ServiceRegistry::instance().getService<UiFrameService>();
	m_uiFrameService->addWidget(m_settingWidget, "设置");
	m_uiFrameService->addWidget(m_projectTreeWidget, "模型管理");
	QStackedWidget* stackWidget = m_settingWidget->getStackedWidget();
	stackWidget->setObjectName("projectSettingStackWidget");
	m_projectTreeWidget->setStackedWidget(stackWidget);
    connect(m_projectTreeWidget, &ProjectTreeWidget::projectTabActivated,
        this, [this](const QString& manifest) { openProject(manifest); });
    connect(m_projectTreeWidget, &ProjectTreeWidget::projectTabCloseRequested,
        this, &ProjectManager::closeProjectTab);

	this->initRibbonActionConn();
    m_userActivity.start();
    // Only auto-save during actual user idle periods; manual Ctrl+S is always
    // available. This does not make the synchronous module snapshot asynchronous.
    if (qApp) qApp->installEventFilter(this);
    // Opening a project only cleans folders that were already stale at that
    // moment. Rescan periodically to catch another CAE instance that quits
    // while this one remains open. This runs only file cleanup, not meshing.
    auto* meshCacheTimer = new QTimer(this);
    meshCacheTimer->setInterval(5 * 60 * 1000);
    connect(meshCacheTimer, &QTimer::timeout, this, []() {
        for (const QString& root : sessionMeshProjects())
            QThreadPool::globalInstance()->start([root]() { cleanProjectScratch(root); });
    });
    meshCacheTimer->start();
    // Keep the current session's working BREP/mesh available while CAE runs.
    // At clean shutdown it is no longer needed: remove run-currentPID for
    // every project opened by this process. Never delete a live worker's data.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
            this, [this]() {
        if (!canChangeProject()) return;
        for (const QString& root : sessionMeshProjects())
            purgeOwnMeshSession(root);
    });
    m_autosaveTimer=new QTimer(this);
    connect(m_autosaveTimer, &QTimer::timeout, this, [this] {
        // Auto-save is a full UI-thread snapshot: it must not race a mesh,
        // solver or optimization task, including mesh result finalization.
        // Skipped periods are retried by the next regular timer tick.
        if (m_projectTempFolder.isEmpty() || !canChangeProject() ||
            !m_userActivity.isValid() || m_userActivity.elapsed() < kAutosaveIdleMs ||
            QApplication::activeModalWidget() ||
            QApplication::mouseButtons() != Qt::NoButton ||
            (m_loadingTextLabel && m_loadingTextLabel->isVisible())) return;
        for (auto* top : QApplication::topLevelWidgets())
            if (auto* page = qobject_cast<BasePage*>(top))
                if (!page->canLeave()) return;
        EventManager::instance().sendEvent(PublicConstants::kActionSaveProject,
            {{QStringLiteral("automatic"), true}});
        if (m_statusBar && m_lastSaveSucceeded)
            m_statusBar->showMessage(QStringLiteral("工程已定时保存"), 3000);
    });
    EventManager::instance().registerHandler(QStringLiteral("project.autosave.changed"),this,[this](const QVariantMap&){configureAutosave();});configureAutosave();
    EventManager::instance().registerHandler(QStringLiteral("project.parameters.open"),this,[this](const QVariantMap&){if(m_projectTempFolder.isEmpty())return;if(auto* parameters=ServiceRegistry::instance().getService<GlobalParameterService>())showSettingPage(parameters->newGlobalParameterSettingWidget());});
    EventManager::instance().registerHandler(QStringLiteral("project.files.check"),this,[this](const QVariantMap&){openProjectArchive();});

	connect(m_projectTreeWidget, &ProjectTreeWidget::deletePageSig, this,
		[this](QString uuid)
		{
			this->onDeletePageSig(uuid);
		});
	EventManager::instance().registerHandler(
		PublicConstants::kEventLoadComplete, this,
		[this](const QVariantMap& data)
		{
			qDebug() << "m_outputService";

			m_outputService = ServiceRegistry::instance().getService<OutputService>();
			qDebug() << "end m_outputService";

			// 自动查找主窗口状态栏
			m_statusBar = nullptr;
			for (QWidget* topWidget : QApplication::topLevelWidgets())
			{
				QMainWindow* mainWin = qobject_cast<QMainWindow*>(topWidget);
				if (mainWin)
				{
					m_statusBar = mainWin->statusBar();
					m_statusBar->setStyleSheet(R"(
						QStatusBar::item {
							border: none;
							border-width: 0px;
							padding: 0px;
							margin: 0px;
						}
					)");
					break;
				}
			}
			if (!m_statusBar) return;
		});

	// ============ 加载动画信号绑定（极简） ============
	connect(this, &ProjectManager::sigLoadingStart, this, [this](const QString& text) {
		if (!m_statusBar) return;

		// 只在第一次调用时初始化控件，后续直接复用
		if (!m_loadingGifLabel)
		{
			// 创建 GIF 容器 Label
			m_loadingGifLabel = new QLabel(m_statusBar);
			m_loadingGifLabel->setAlignment(Qt::AlignCenter);
			m_loadingGifLabel->setContentsMargins(0, 0, 3, 0); // gif和文字间距

			// 创建 QMovie
			m_loadingMovie = new QMovie(":/resources/icon/loading.gif", QByteArray(), m_loadingGifLabel);
			m_loadingGifLabel->setMovie(m_loadingMovie);

			// 创建文本标签
			m_loadingTextLabel = new QLabel(m_statusBar);

			// 一次性加入状态栏，永远固定在布局树中
			m_statusBar->addWidget(m_loadingGifLabel);
			m_statusBar->addWidget(m_loadingTextLabel);
		}

		// 更新文本内容
		m_loadingTextLabel->setText(text);

		// 显式显示控件
		m_loadingGifLabel->show();
		m_loadingTextLabel->show();

		// 启动动画
		if (m_loadingMovie && m_loadingMovie->state() != QMovie::Running)
		{
			m_loadingMovie->start();
		}
		});

	connect(this, &ProjectManager::sigLoadingStop, this, [this](bool success, const QString& msg) {
		if (!m_statusBar) return;

		// 停止动画并隐藏控件
		if (m_loadingMovie) m_loadingMovie->stop();
		if (m_loadingGifLabel) m_loadingGifLabel->hide();
		if (m_loadingTextLabel) m_loadingTextLabel->hide();

		// 状态栏弹出结果提示
		if (success)
		{
			m_statusBar->showMessage(msg, 1000);
		}
		else
		{
			m_statusBar->showMessage(msg, 1000);
		}
		});
}

ProjectManager::~ProjectManager()
{
	if (m_projectTreeWidget)
	{
		delete m_projectTreeWidget;
		m_projectTreeWidget = nullptr;
	}
	if (m_settingWidget)
	{
		delete m_settingWidget;
		m_settingWidget = nullptr;
	}
	if (m_loadingMovie)
	{
		m_loadingMovie->stop();
	}
}

void ProjectManager::configureAutosave()
{
    const int minutes=QSettings().value(QStringLiteral("project/autosaveMinutes"),0).toInt();
    m_autosaveTimer->stop();if(minutes>=1&&minutes<=120)m_autosaveTimer->start(minutes*60*1000);
}

void ProjectManager::initRibbonActionConn()
{
	EventManager::instance().registerHandler(PublicConstants::kActionNewProject, this,
		[this](const QVariantMap&)
		{
			this->newProject();
		});
	EventManager::instance().registerHandler(PublicConstants::kActionOpenProject, this,
		[this](const QVariantMap& data)
		{
			this->openProject(data.value(QStringLiteral("path")).toString());
		});
	EventManager::instance().registerHandler(PublicConstants::kActionSaveProject, this,
		[this](const QVariantMap&)
		{
			this->saveProject();
		});
	EventManager::instance().registerHandler(PublicConstants::kActionExportCurrentDatabase, this,
		[this](const QVariantMap&)
		{
			this->exportCurDatabase();
		});
	EventManager::instance().registerHandler(PublicConstants::kActionEXitProject, this,
		[this](const QVariantMap&)
		{
			this->exitProject();
		});

	EventManager::instance().registerHandler(PublicConstants::kEventQuitApp, this,
		[this](const QVariantMap& data)
		{
			this->saveProject();
		});
}

void ProjectManager::addTreeItem(ProjectNode* node)
{
	if (!m_rootNode || !node)
	{
		return;
	}
	node->setData(0, Qt::UserRole, QVariant::fromValue(node));
	m_rootNode->addChild(node);
    // Same root order as ProjectTreeWidget::refreshTreePresentation().
    // The root can be added before other plugin nodes, hence insertion order
    // alone is not reliable when opening an existing project.
    auto rank = [](QTreeWidgetItem* item) -> int {
        const QString kind = item->data(0, ProjectNode::RoleKind).toString();
        const QString module = item->data(0, ProjectNode::RoleModule).toString();
        if (module == QLatin1String("Geometry")) return 10;
        if (module == QLatin1String("Mesh")) return 20;
        if (module == QLatin1String("Material")) return 30;
        if (module == QLatin1String("PhysicalField") || module == QLatin1String("PreProcessing")) return 40;
        if (module == QLatin1String("Solver")) return 50;
        if (module == QLatin1String("PostProcessing")) return 70;
        return 80;
    };
    const int from = m_rootNode->indexOfChild(node);
    for (int to = 0; to < from; ++to) {
        if (rank(m_rootNode->child(to)) > rank(node)) {
            m_rootNode->insertChild(to, m_rootNode->takeChild(from));
            break;
        }
    }
}

  void ProjectManager::setCurrentItem(ProjectNode* node)
  {
  	if (!m_projectTreeWidget || !node)
  	{
  		return;
  	}
  	if (auto* treeWidget = m_projectTreeWidget->getTreeWidget())
  	{
  		treeWidget->setCurrentItem(node);
        if (treeWidget->currentItem() == node && node->getPage() && m_uiFrameService)
            m_uiFrameService->setWidgetVisible(m_settingWidget, true);
  	}
  }

  void ProjectManager::showSettingPage(BasePage* page)
  {
  	if (!m_settingWidget || !page)
  	{
  		return;
  	}
  	QStackedWidget* stack = m_settingWidget->getStackedWidget();
  	QWidget* widget = page->getWidget();
  	if (!stack || !widget)
  	{
  		return;
  	}
    if (auto* previous = qobject_cast<BasePage*>(stack->currentWidget()))
    {
        if (previous != page) {
            if (!previous->canLeave()) return;
            previous->beforeUnload();
        }
    }
    if (stack->indexOf(widget) == -1)
  	{
  		stack->addWidget(widget);
  	}
  	stack->setCurrentWidget(widget);
	page->applyDeferredLoadJson();
        page->beforeLoad();
  }
  
  ProjectNode* ProjectManager::findNodeByUuid(const QString& uuid)
  {
  	if (!m_rootNode || uuid.isEmpty())
  	{
  		return nullptr;
  	}
  	return findNodeRecursive(m_rootNode, uuid);
  }

void ProjectManager::setNodeDimmed(const QString& uuid, bool dimmed)
{
	ProjectNode* node = findNodeByUuid(uuid);
	if (!node)
	{
		return;
	}
	const QIcon icon = ProjectTreeIcons::icon(ProjectTreeIcons::symbol(
        QStringLiteral("Geometry"), node->data(0, ProjectNode::RoleKind).toString(), false));
	node->setIcon(0, icon);
	node->setData(0, ProjectNode::RoleDimmed, dimmed);
	node->setForeground(0, dimmed ? QBrush(QColor(120, 128, 140)) : QBrush());
}

void ProjectManager::startLoadingTip(const QString& text)
{
    ++m_backgroundOperations;
	emit sigLoadingStart(text);
}

void ProjectManager::stopLoadingTip(bool success, const QString& text)
{
    m_backgroundOperations=qMax(0,m_backgroundOperations-1);
	emit sigLoadingStop(success, text);
}

bool ProjectManager::eventFilter(QObject* watched, QEvent* event)
{
    if (event) {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseMove:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::TouchBegin:
        case QEvent::TabletPress:
        case QEvent::InputMethod:
            m_userActivity.restart();
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
}

bool ProjectManager::canChangeProject() const
{
    bool meshing = false;
    if (auto* service = ServiceRegistry::instance().getService<MeshModuleControllerService>())
        if (auto* object = dynamic_cast<QObject*>(service))
            QMetaObject::invokeMethod(object, "isMeshOperationBusy", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, meshing));
    return !meshing && !ProjectOpenState::active() && !m_saveInProgress &&
        m_backgroundOperations == 0 &&
        !PublicVariables::instance().get(QStringLiteral("solver.running")).toBool() &&
        !PublicVariables::instance().get(QStringLiteral("solver.batch.running")).toBool() &&
        !PublicVariables::instance().get(QStringLiteral("project.archive.busy")).toBool();
}

bool ProjectManager::saveBeforeProjectSwitch()
{
    if (m_projectEnginePath.isEmpty()) return true;
    // Flush the active editor into the model before persisting its modules.
    if (m_settingWidget) {
        if (auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget()))
            page->beforeUnload();
    }
    saveProject();
    if (m_lastSaveSucceeded) return true;
    QMessageBox::warning(m_projectTreeWidget, QStringLiteral("无法切换工程"),
        QStringLiteral("当前工程未能完整保存。请先处理保存错误，再切换或关闭工程。"));
    return false;
}

void ProjectManager::refreshOpenProjectTabs()
{
    if (m_projectTreeWidget)
        m_projectTreeWidget->setOpenProjects(m_openProjectManifests, m_projectEnginePath);
}

void ProjectManager::unloadActiveProject()
{
    if (auto* stack = m_settingWidget ? m_settingWidget->getStackedWidget() : nullptr)
        if (auto* page = qobject_cast<BasePage*>(stack->currentWidget())) page->beforeUnload();
    if (auto* service = ServiceRegistry::instance().getService<PostProcessingService>()) service->closeProject();
    if (auto* service = ServiceRegistry::instance().getService<SolverService>()) service->closeProject();
    if (auto* service = ServiceRegistry::instance().getService<PhysicalFieldService>()) service->closeProject();
    if (auto* service = ServiceRegistry::instance().getService<MaterialManagerService>()) service->closeProject();
    if (auto* service = ServiceRegistry::instance().getService<MeshModuleControllerService>()) service->closeProject();
    if (auto* service = ServiceRegistry::instance().getService<PreProcessingService>()) service->closeProject();
    if (m_projectTreeWidget) m_projectTreeWidget->clearProjectTree();
    m_rootNode = nullptr;
    m_projectName.clear();
    m_projectPath.clear();
    m_projectTempFolder.clear();
    m_projectEnginePath.clear();
    QSettings().remove(QStringLiteral("project/currentManifest"));
    QString error;
    setProjectDirectory(QString(), &error);
}

void ProjectManager::closeProjectTab(const QString& manifestPath)
{
    const int index = m_openProjectManifests.indexOf(manifestPath);
    if (index < 0) return;
    if (!canChangeProject()) {
        QMessageBox::information(m_projectTreeWidget, QStringLiteral("无法关闭工程"),
            QStringLiteral("请先结束网格、求解、优化或工程打包任务。"));
        refreshOpenProjectTabs();
        return;
    }
    if (manifestPath != m_projectEnginePath) {
        m_selectedNodeByProject.remove(manifestPath);
        m_openProjectManifests.removeAt(index);
        refreshOpenProjectTabs();
        return;
    }
    if (m_settingWidget) {
        if (auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget()))
            if (!page->canLeave()) { refreshOpenProjectTabs(); return; }
    }
    if (!saveBeforeProjectSwitch()) { refreshOpenProjectTabs(); return; }
    if (m_openProjectManifests.size() > 1) {
        const QString next = m_openProjectManifests.at(index == 0 ? 1 : index - 1);
        openProject(next);
        if (m_projectEnginePath != next) { refreshOpenProjectTabs(); return; }
        m_openProjectManifests.removeAll(manifestPath);
        m_selectedNodeByProject.remove(manifestPath);
    } else {
        const QScopedValueRollback<bool> closing(m_saveInProgress, true);
        ProjectOpenState::setActive(true);
        unloadActiveProject();
        ProjectOpenState::setActive(false);
        m_openProjectManifests.clear();
        m_selectedNodeByProject.clear();
    }
    refreshOpenProjectTabs();
}

void ProjectManager::openProject(const QString& path)
{
    const auto keepTabsSynchronized = qScopeGuard([this] { refreshOpenProjectTabs(); });
    if (!canChangeProject()) {
        QMessageBox::information(m_projectTreeWidget, QStringLiteral("无法切换工程"),
            QStringLiteral("请先结束网格、求解、优化或工程打包任务。"));
        refreshOpenProjectTabs();
        return;
    }
    if (m_settingWidget) {
        auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget());
        if (page && !page->canLeave()) return;
    }
	// todo 打开工程文件
    QWidget* dialogParent = m_projectTreeWidget ? m_projectTreeWidget->window() : nullptr;
    QSettings settings;
    const QString initialDirectory = !m_projectTempFolder.isEmpty() ? m_projectTempFolder
        : settings.value("project/lastOpenDirectory", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
	QString smprjo_path = path;
    if (smprjo_path.isEmpty()) {
        QFileDialog dialog(dialogParent, tr("选择工程文件"), initialDirectory);
        dialog.setNameFilter(tr("CAE 工程 (*.xml)"));
        dialog.setFilter(QDir::Files);
        if (dialog.exec() == QDialog::Accepted) smprjo_path = dialog.selectedFiles().first();
    }
	if (smprjo_path == "") { refreshOpenProjectTabs(); return; }
    smprjo_path = QFileInfo(smprjo_path).absoluteFilePath();
    const QString canonicalManifest = QFileInfo(smprjo_path).canonicalFilePath();
    if (!canonicalManifest.isEmpty()) smprjo_path = canonicalManifest;
    // Re-selecting the active tab is a no-op, not a destructive reload.
    if (!m_projectEnginePath.isEmpty() && !canonicalManifest.isEmpty() &&
        canonicalManifest == QFileInfo(m_projectEnginePath).canonicalFilePath()) {
        refreshOpenProjectTabs();
        return;
    }
    QElapsedTimer totalClock; totalClock.start();
    ProjectLoadTiming timing("project.open",true);
	const QFileInfo fileInfo(smprjo_path);
	QString nextProjectName;
	QVariantMap manifestGlobals;
	QString preflightError;
	if (!readProjectManifest(smprjo_path, &nextProjectName, &manifestGlobals,
		&preflightError))
	{
		const QString message = QStringLiteral("Project manifest is invalid; current project was kept: %1")
			.arg(preflightError);
		qWarning().noquote() << message;
		if (m_outputService)
			m_outputService->outputLog(message);
		return;
	}
	if (nextProjectName.isEmpty())
		nextProjectName = fileInfo.completeBaseName();

	// The selected manifest is the location authority. <Name> is display data;
	// deriving paths from it opens an empty sibling directory after a rename or
	// encoding change.
	const QString nextProjectTempFolder = fileInfo.dir().absolutePath();
	QDir parentDir(nextProjectTempFolder);
	const QString nextProjectPath = parentDir.cdUp()
		? parentDir.absolutePath()
		: nextProjectTempFolder;
	const QString nextProjectEnginePath = fileInfo.absoluteFilePath();
    // A newly opened file should start on the project overview. Switching back
    // to a tab that is already open still restores that project's last editor.
    const bool switchingOpenProject = m_openProjectManifests.contains(nextProjectEnginePath);

    // Legacy TMSR7 stored the coordinate declaration only under Mesh.
    // Migrate at read time; all subsequent saves use the project manifest.
    if (!manifestGlobals.contains(ProjectLengthUnit::key()))
        manifestGlobals.insert(ProjectLengthUnit::key(), oldMeshUnit(nextProjectTempFolder));

	if (!QDir(nextProjectTempFolder).exists())
		preflightError = QStringLiteral("Project directory does not exist.");
	if (!preflightError.isEmpty() ||
		!validateProjectDirectoryOwner(&preflightError) ||
		!preflightManifestGlobalCommit(manifestGlobals, &preflightError) ||
		!validateProjectModuleFiles(nextProjectTempFolder, &preflightError))
	{
		const QString message = QStringLiteral("Project preflight failed; current project was kept: %1")
			.arg(preflightError);
		qWarning().noquote() << message;
		if (m_outputService)
			m_outputService->outputLog(message);
		return;
	}

	// Closing module-owned roots can change the current tree item. Block that
    // Legacy projects without unit metadata require one explicit size check.
    // Nothing is rescaled here: users must not get silently incorrect physics.
    if (manifestGlobals.value(ProjectLengthUnit::key()).toString()
        == QStringLiteral("unknown"))
    {
        const auto answer = QMessageBox::question(
            dialogParent, tr("旧工程长度确认"),
            tr("这个旧工程没有记录长度单位。\n\n"
               "新工程统一使用米（m）。现有几何与网格数值是否原本就是按米建立的？\n\n"
               "选择「是」将按米解释原数值，不会缩放模型；"
               "选择「否」将保留旧工程原状，可在工程根节点选择实际的旧工程单位。"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer == QMessageBox::Yes)
            manifestGlobals.insert(ProjectLengthUnit::key(), QStringLiteral("m"));
    }

    // The old project remains editable until preflight succeeds. Save it before
    // releasing its module contexts so edits cannot leak or be discarded.
    if (!saveBeforeProjectSwitch()) { refreshOpenProjectTabs(); return; }
    if (!m_projectEnginePath.isEmpty() && m_projectTreeWidget) {
        if (auto* current = m_projectTreeWidget->getTreeWidget()->currentItem())
            m_selectedNodeByProject.insert(m_projectEnginePath,
                current->data(0, ProjectNode::RoleUuid).toString());
    }
    settings.setValue("project/lastOpenDirectory", nextProjectTempFolder);
    timing.mark("preflight");
    ProjectOpenState::setActive(true);
    const auto finishTransaction=qScopeGuard([] { ProjectOpenState::setActive(false); });
    // A project can create geometry, mesh, solver and post-processing nodes in
    // several passes. Do not paint intermediate trees while the loading dialog
    // pumps GUI events; display the complete ordered tree once at commit.
    QTreeWidget* loadingTree = m_projectTreeWidget
        ? m_projectTreeWidget->getTreeWidget() : nullptr;
    const bool treeWasUpdating = loadingTree && loadingTree->updatesEnabled();
    if (loadingTree) loadingTree->setUpdatesEnabled(false);
    const auto restoreTreeUpdates = qScopeGuard([loadingTree, treeWasUpdating] {
        if (loadingTree) loadingTree->setUpdatesEnabled(treeWasUpdating);
    });
    ProjectOpenDialog opening(nextProjectName, dialogParent);
    opening.show();
    const auto showStage = [&](int phase, const QString& stage) {
        opening.setStage(phase, stage);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    };
    showStage(1, tr("正在恢复工程…"));
    const auto closeOpening = qScopeGuard([&]() { opening.close(); });

	// Closing module-owned roots can change the current tree item. Block that
	// signal before teardown so old pages cannot re-enter scene switching.
	QSignalBlocker projectTreeSignals(m_projectTreeWidget->m_treeWidget);
    // Save the active page while the old project still owns the directory.
    // buildDefaultProjectTree runs after the directory commit below.
    if (m_settingWidget)
        if (auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget()))
            page->beforeUnload();
    m_projectTreeWidget->m_treeWidget->setCurrentItem(nullptr);

	// Modules that own tree nodes or scene props must release their runtime state
	// before QTreeWidget::clear() destroys those nodes. Keeping only Geometry in
	// this phase leaves mesh/post/solver with dangling pointers across project opens.
	if (auto* postProcessingService =
		ServiceRegistry::instance().getService<PostProcessingService>())
	{
		postProcessingService->closeProject();
	}
	if (auto* solverService = ServiceRegistry::instance().getService<SolverService>())
	{
		solverService->closeProject();
	}
	if (auto* physicalFieldService = ServiceRegistry::instance().getService<PhysicalFieldService>())
	{
		physicalFieldService->closeProject();
	}
	if (auto* materialService = ServiceRegistry::instance().getService<MaterialManagerService>())
	{
		materialService->closeProject();
	}
	if (auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>())
	{
		meshService->closeProject();
	}
	if (auto* preProcessingService =
		ServiceRegistry::instance().getService<PreProcessingService>())
	{
		preProcessingService->closeProject();
	}
    timing.mark("closePreviousProject");
	// Only publish the new directory after the previous project has been closed;
	// close hooks must continue to observe the project they are releasing.
	if (!setProjectDirectory(nextProjectTempFolder, &preflightError) ||
		!applyManifestGlobals(manifestGlobals, &preflightError))
	{
		const QString message = QStringLiteral("Project state commit failed: %1")
			.arg(preflightError);
		qCritical().noquote() << message;
		if (m_outputService)
			m_outputService->outputLog(message);
		return;
	}
	m_projectName = nextProjectName;
	m_projectPath = nextProjectPath;
	m_projectTempFolder = nextProjectTempFolder;
	m_projectEnginePath = nextProjectEnginePath;

	m_projectTreeWidget->buildDefaultProjectTree(m_projectName);
	m_rootNode = m_projectTreeWidget->m_rootNode;

	// 按“新建工程”一致的顺序恢复模块，保证树节点顺序稳定。
    if(auto* parameters=ServiceRegistry::instance().getService<GlobalParameterService>())parameters->newProject();
	//    if (auto* globalParameterService =
	//    ServiceRegistry::instance().getService<GlobalParameterService>())
	//    {
	//        globalParameterService->newProject();
	//    }

	bool modulesLoaded = true;
    showStage(2, tr("正在读取几何…"));
	if (auto* preProcessingService = ServiceRegistry::instance().getService<PreProcessingService>())
		modulesLoaded = preProcessingService->loadProject() && modulesLoaded;
    timing.mark("geometry");
    showStage(3, tr("正在读取网格及边界映射…"));
	if (auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>())
		modulesLoaded = meshService->loadProject() && modulesLoaded;
    timing.mark("mesh");
    showStage(4, tr("正在恢复材料和边界条件…"));
	if (auto* materialManagerService =
		ServiceRegistry::instance().getService<MaterialManagerService>())
		modulesLoaded = materialManagerService->loadProject() && modulesLoaded;
	if (auto* physicalFieldService = ServiceRegistry::instance().getService<PhysicalFieldService>())
		modulesLoaded = physicalFieldService->loadProject() && modulesLoaded;

	if (auto* solverService = ServiceRegistry::instance().getService<SolverService>())
		modulesLoaded = solverService->loadProject() && modulesLoaded;
    timing.mark("legacyAnalysisModules");
    showStage(5, tr("正在恢复后处理…"));
	if (auto* postProcessingService =
		ServiceRegistry::instance().getService<PostProcessingService>())
		modulesLoaded = postProcessingService->loadProject() && modulesLoaded;
    timing.mark("postProcessing");
    // Restore extension cases after Geometry/Mesh are complete, within the same
    // scene transaction. Timer callbacks must not restore a half-loaded project.
    EventManager::instance().sendEvent(QString::fromLatin1(ProjectOpenState::finishedEvent),
        QVariantMap{{QStringLiteral("project_dir"),nextProjectTempFolder}});
    // The extension restores its tree nodes synchronously on the finished
    // event. Sort/expand while updates are still suspended.
    m_projectTreeWidget->finalizeProjectTreePresentation();
    timing.mark("extensionCaseRestore");


	// 代理模型暂不参与打开恢复。
	// if (auto* surrogateService =
	// ServiceRegistry::instance().getService<SurrogateModelService>())
	// {
	//     surrogateService->loadProject();
	// }

	// The root was selected while tree signals were blocked, so selecting the
	// same item after unblocking would not emit currentItemChanged. Commit the
	// tree/scene transition explicitly with one root selection event.
	QTreeWidget* treeWidget = m_projectTreeWidget ? m_projectTreeWidget->m_treeWidget : nullptr;
	if (treeWidget)
		treeWidget->setCurrentItem(nullptr);
	projectTreeSignals.unblock();
	if (auto* visualService = ServiceRegistry::instance().getService<VisualWidgetService>())
		visualService->showVisualizationView();
    if (treeWidget && m_rootNode) {
        const QString savedNode = switchingOpenProject
            ? m_selectedNodeByProject.value(m_projectEnginePath) : QString();
        ProjectNode* target = savedNode.isEmpty() ? nullptr : findNodeByUuid(savedNode);
        treeWidget->setCurrentItem(target ? target : m_rootNode);
    }
    timing.mark("treeAndViewCommit");
    opening.close();
    ProjectHistory::remember(fileInfo.absoluteFilePath());
    ProjectOpenState::setActive(false);
    if (auto* visual=ServiceRegistry::instance().getService<VisualWidgetService>()) visual->render();
    timing.mark("firstFrame");
    if (m_outputService) m_outputService->outputLog(
        QStringLiteral("[工程打开] 模块与首帧恢复%1，用时 %2 秒。")
            .arg(modulesLoaded ? QStringLiteral("完成") : QStringLiteral("存在错误"))
            .arg(totalClock.elapsed()/1000.0,0,'f',2));
    if (!m_openProjectManifests.contains(m_projectEnginePath))
        m_openProjectManifests.append(m_projectEnginePath);
    refreshOpenProjectTabs();
	if (!modulesLoaded)
	{
		const QString message = QStringLiteral("One or more project modules failed to load.");
		qCritical().noquote() << message;
		if (m_outputService)
			m_outputService->outputLog(message);
	}
}

void ProjectManager::saveProject()
{
    m_lastSaveSucceeded = false;
    // A manual save needs the same barrier: snapshotting mutable UI/module
    // state while a solver or mesher edits it can corrupt a project.
    if (!canChangeProject()) {
        if (m_statusBar && !m_saveInProgress)
            m_statusBar->showMessage(QStringLiteral("正在计算或处理工程，请完成后再保存。"), 4000);
        return;
    }
    const QScopedValueRollback<bool> saving(m_saveInProgress, true);
    if (m_settingWidget) {
        auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget());
        if (page && !page->canLeave()) return;
    }
	qDebug() << "[ProjectManager] saveProject begin, tempFolder =" << m_projectTempFolder;
	if (m_projectTempFolder.isEmpty())
	{
		qWarning() << "[ProjectManager] saveProject abort: temp folder is empty";
		return;
	}

    bool modulesSaved=true;
    ProjectLoadTiming timing("project.save");

	if (auto* postProcessingService =
		ServiceRegistry::instance().getService<PostProcessingService>())
	{
		qDebug() << "[ProjectManager] saveProject -> PostProcessingService::saveProject() begin";
		modulesSaved=postProcessingService->saveProject()&&modulesSaved;
		qDebug() << "[ProjectManager] saveProject -> PostProcessingService::saveProject() end";
	}
    timing.mark("postProcessing");

	if (auto* preProcessingService = ServiceRegistry::instance().getService<PreProcessingService>())
	{
		qDebug() << "[ProjectManager] saveProject -> PreProcessingService::saveProject() begin";
		modulesSaved=preProcessingService->saveProject()&&modulesSaved;
		qDebug() << "[ProjectManager] saveProject -> PreProcessingService::saveProject() end";
	}
    timing.mark("geometry");

	if (auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>())
	{
		qDebug() << "[ProjectManager] saveProject -> MeshModuleControllerService::saveProject() begin";
		modulesSaved=meshService->saveProject()&&modulesSaved;
		qDebug() << "[ProjectManager] saveProject -> MeshModuleControllerService::saveProject() end";
	}
    timing.mark("mesh");


	if (auto* materialManagerService =
		ServiceRegistry::instance().getService<MaterialManagerService>())
	{
		qDebug() << "[ProjectManager] saveProject -> MaterialManagerService::saveProject() begin";
        if (!materialManagerService->saveProject()) {
            if (m_outputService) m_outputService->outputLog(QStringLiteral("[ERROR] 材料保存未完成，工程保存已中止。"));
            return;
        }
		qDebug() << "[ProjectManager] saveProject -> MaterialManagerService::saveProject() end";
	}




	if (auto* solverService = ServiceRegistry::instance().getService<SolverService>())
	{
		qDebug() << "[ProjectManager] saveProject -> SolverService::saveProject() begin";
		modulesSaved=solverService->saveProject()&&modulesSaved;
		qDebug() << "[ProjectManager] saveProject -> SolverService::saveProject() end";
	}



	if (auto* physicalFieldService = ServiceRegistry::instance().getService<PhysicalFieldService>())
	{
		qDebug() << "[ProjectManager] saveProject -> PhysicalFieldService::saveProject() begin";
		modulesSaved=physicalFieldService->saveProject()&&modulesSaved;
		qDebug() << "[ProjectManager] saveProject -> PhysicalFieldService::saveProject() end";
	}

	// 代理模型暂不参与工程保存。
	// if (auto* surrogateService =
	// ServiceRegistry::instance().getService<SurrogateModelService>())
	// {
	//     surrogateService->saveProject();
	// }

    timing.mark("otherModules");
    // Do not commit a new manifest when any module failed to save.
    m_lastSaveSucceeded = modulesSaved && writeProjectManifest();
    if(!m_lastSaveSucceeded&&m_outputService)m_outputService->outputLog(QStringLiteral("[ERROR] 工程部分模块未能保存，请检查日志及磁盘空间。"));
    timing.mark("manifest");
	qDebug() << "[ProjectManager] saveProject end";
}

void ProjectManager::newProject()
{
    if (!canChangeProject()) {
        QMessageBox::information(m_projectTreeWidget, QStringLiteral("无法新建工程"),
            QStringLiteral("请先结束网格、求解或工程打包任务。")); return;
    }
    if (m_settingWidget) {
        auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget());
        if (page && !page->canLeave()) return;
    }
	ProjectSetupDialog dialog;
	if (dialog.exec() != QDialog::Accepted)
	{
		return;
	}

    const QString targetFolder = QDir(dialog.projectPath()).filePath(dialog.projectName());
    for (const QString& manifest : m_openProjectManifests) {
        if (QFileInfo(manifest).absolutePath().compare(QFileInfo(targetFolder).absoluteFilePath(),
#ifdef Q_OS_WIN
            Qt::CaseInsensitive
#else
            Qt::CaseSensitive
#endif
            ) == 0) {
            QMessageBox::warning(m_projectTreeWidget, QStringLiteral("工程已打开"),
                QStringLiteral("不能覆盖当前已打开的工程，请使用其他工程名称或目录。"));
            return;
        }
    }
    if (!saveBeforeProjectSwitch()) return;
    QString error;
    if (!createNewProjectAt(dialog.projectPath(), dialog.projectName(), true, &error))
        if (!error.isEmpty() && error != QStringLiteral("已取消"))
            QMessageBox::warning(nullptr, QStringLiteral("新建工程失败"), error);
}

bool ProjectManager::createNewProjectAt(const QString& projectPath,
                                       const QString& projectName,
                                       bool askOverwrite,
                                       QString* failureReason)
{
    if (projectPath.isEmpty() || projectName.isEmpty())
        return false;
    if (!askOverwrite && QFileInfo::exists(QDir(projectPath).filePath(projectName)))
        return false;

	const QString nextProjectTempFolder = QDir(projectPath).filePath(projectName);
	const QString nextProjectEnginePath =
		QDir(nextProjectTempFolder).filePath(projectName + ".xml");
	QString projectCommitError;
	if (!validateProjectDirectoryOwner(&projectCommitError) ||
		!preflightManifestGlobalCommit(QVariantMap{}, &projectCommitError))
	{
		qWarning().noquote() << "New project preflight failed:" << projectCommitError;
        if (failureReason) *failureReason = QStringLiteral("工程初始化检查失败：%1").arg(projectCommitError);
		return false;
	}
    // Stage an overwrite instead of deleting the previous project up front.
    // In particular, a previously opened project can still own Windows file
    // handles. A failed rename must leave its files untouched.
    QString previousProjectBackup;
    if (QFileInfo::exists(nextProjectTempFolder))
    {
        if (!askOverwrite)
        {
            if (failureReason) *failureReason = QStringLiteral("同名工程目录已经存在。");
            return false;
        }
        const auto response = QMessageBox::question(nullptr, QStringLiteral("覆盖工程"),
            QStringLiteral("工程“%1”已存在，是否覆盖？")
                .arg(projectName), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (response != QMessageBox::Yes)
        {
            if (failureReason) *failureReason = QStringLiteral("已取消");
            return false;
        }
        previousProjectBackup = nextProjectTempFolder + QStringLiteral(".replacement-backup-")
            + QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!QDir().rename(nextProjectTempFolder, previousProjectBackup))
        {
            if (failureReason) *failureReason = QStringLiteral(
                "原工程目录无法暂存，请关闭占用工程文件的程序后重试。原工程未删除。");
            return false;
        }
    }
    // The staging rename has made the destination vacant. Never repeat the
    // overwrite prompt or delete it recursively from the folder helper.
    if (!createProjectFilesFolder(projectPath, projectName, false))
    {
        if (!previousProjectBackup.isEmpty())
            QDir().rename(previousProjectBackup, nextProjectTempFolder);
        if (failureReason) *failureReason = QStringLiteral("创建新工程目录失败，原工程已尝试恢复。");
        return false;
    }
    QTreeWidget* loadingTree = m_projectTreeWidget
        ? m_projectTreeWidget->getTreeWidget() : nullptr;
    const bool treeWasUpdating = loadingTree && loadingTree->updatesEnabled();
    if (loadingTree) loadingTree->setUpdatesEnabled(false);
    const auto restoreTreeUpdates = qScopeGuard([loadingTree, treeWasUpdating] {
        if (loadingTree) loadingTree->setUpdatesEnabled(treeWasUpdating);
    });
	QSignalBlocker projectTreeSignals(m_projectTreeWidget->m_treeWidget);
	// Release every module that owns runtime tree nodes/scene props before the
	// project tree destroys them.
	if (auto* postProcessingService =
		ServiceRegistry::instance().getService<PostProcessingService>())
	{
		postProcessingService->closeProject();
	}
	if (auto* solverService = ServiceRegistry::instance().getService<SolverService>())
	{
		solverService->closeProject();
	}
	if (auto* physicalFieldService = ServiceRegistry::instance().getService<PhysicalFieldService>())
	{
		physicalFieldService->closeProject();
	}
	if (auto* materialService = ServiceRegistry::instance().getService<MaterialManagerService>())
	{
		materialService->closeProject();
	}
	if (auto* meshService = ServiceRegistry::instance().getService<MeshModuleControllerService>())
	{
		meshService->closeProject();
	}
	if (auto* preProcessingService =
		ServiceRegistry::instance().getService<PreProcessingService>())
	{
		preProcessingService->closeProject();
	}
	if (!setProjectDirectory(nextProjectTempFolder, &projectCommitError) ||
		!applyManifestGlobals(QVariantMap{}, &projectCommitError))
	{
		qCritical().noquote() << "New project state commit failed:" << projectCommitError;
		return false;
	}
    // All newly created projects use metres as their native geometry/mesh unit.
    // Legacy project declarations are retained when opening them (no silent rescaling).
    ProjectLengthUnit::setCurrent(QStringLiteral("m"));
    PublicVariables::instance().set(ProjectLengthUnit::systemVersionKey(),
                                    1, QStringLiteral("project"));
	m_projectName = projectName;
	m_projectPath = projectPath;
	m_projectTempFolder = nextProjectTempFolder;
	m_projectEnginePath = nextProjectEnginePath;

	m_projectTreeWidget->buildDefaultProjectTree(m_projectName);
	m_rootNode = m_projectTreeWidget->m_rootNode;
	if (auto* globalParameterService =
		ServiceRegistry::instance().getService<GlobalParameterService>())
	{
		globalParameterService->newProject();
	}

	if (auto* preProcessingService = ServiceRegistry::instance().getService<PreProcessingService>())
	{
		preProcessingService->newProject();
	}
	if (auto* meshModuleControllerService =
		ServiceRegistry::instance().getService<MeshModuleControllerService>())
	{
		meshModuleControllerService->newProject();
	}
	if (auto* materialManagerService =
		ServiceRegistry::instance().getService<MaterialManagerService>())
	{
		materialManagerService->newProject();
	}

	if (auto* physicalFieldService = ServiceRegistry::instance().getService<PhysicalFieldService>())
	{
		physicalFieldService->newProject();
	}
	// if (auto* boundaryConditionsService =
	//         ServiceRegistry::instance().getService<BoundaryConditionsService>())
	// {
	//     boundaryConditionsService->newProject();
	// }
	// if (auto* solidService = ServiceRegistry::instance().getService<SolidService>())
	// {
	//     solidService->newProject();
	// }


	if (auto* solverService = ServiceRegistry::instance().getService<SolverService>())
	{
		solverService->newProject();
	}
	if (auto* postProcessingService =
		ServiceRegistry::instance().getService<PostProcessingService>())
	{
		postProcessingService->newProject();
	}
	// 代理模型暂不参与新建工程。
	// if (auto* surrogateModelService =
	// ServiceRegistry::instance().getService<SurrogateModelService>())
	// {
	//     surrogateModelService->newProject();
	// }

	// Finish the blocked tree rebuild with one real root-selection event. This
	// also re-applies the default scene policy for a project with/without mesh.
    EventManager::instance().sendEvent(QString::fromLatin1(ProjectOpenState::finishedEvent),
        {{QStringLiteral("project_dir"), nextProjectTempFolder},
         {QStringLiteral("new_project"), true}});
    m_projectTreeWidget->finalizeProjectTreePresentation();
	QTreeWidget* treeWidget = m_projectTreeWidget ? m_projectTreeWidget->m_treeWidget : nullptr;
	if (treeWidget)
		treeWidget->setCurrentItem(nullptr);
	projectTreeSignals.unblock();
	if (auto* visualService = ServiceRegistry::instance().getService<VisualWidgetService>())
		visualService->showVisualizationView();
	if (treeWidget && m_rootNode)
		treeWidget->setCurrentItem(m_rootNode);
    // Do not discard the old project until the new project manifest and
    // module files have been saved successfully.
    saveProject();
    ProjectHistory::remember(m_projectEnginePath);
    if (!m_openProjectManifests.contains(m_projectEnginePath))
        m_openProjectManifests.append(m_projectEnginePath);
    refreshOpenProjectTabs();
    if (!previousProjectBackup.isEmpty())
    {
        if (m_lastSaveSucceeded)
        {
            if (!QDir(previousProjectBackup).removeRecursively())
                qWarning().noquote() << "Old project backup needs manual cleanup:" << previousProjectBackup;
        }
        else
        {
            qWarning().noquote() << "New project not fully saved; previous files retained:" << previousProjectBackup;
        }
    }
    return true;
}


void ProjectManager::exportCurDatabase()
{
    openProjectArchive();
}

void ProjectManager::openProjectArchive()
{
    QWidget* parent=m_projectTreeWidget?m_projectTreeWidget->window():nullptr;
    if(!isHaveProject()){QMessageBox::information(parent,QStringLiteral("工程检查与打包"),QStringLiteral("请先新建或打开工程。"));return;}
    if(m_backgroundOperations>0||m_saveInProgress||ProjectOpenState::active()||PublicVariables::instance().get(QStringLiteral("solver.running")).toBool()||PublicVariables::instance().get(QStringLiteral("project.archive.busy")).toBool()){QMessageBox::information(parent,QStringLiteral("工程检查与打包"),QStringLiteral("请等待当前任务完成后再检查或打包。"));return;}
    if(m_settingWidget)if(auto* page=qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget()))if(!page->canLeave())return;
    EventManager::instance().sendEvent(PublicConstants::kActionSaveProject);if(!m_lastSaveSucceeded){QMessageBox::warning(parent,QStringLiteral("工程检查与打包"),QStringLiteral("工程尚未完整保存，请先处理保存问题。"));return;}
    auto* dialog=new ProjectArchiveDialog(m_projectTempFolder,m_projectEnginePath,parent);dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->show();
}

void ProjectManager::exitProject()
{
    if (!canChangeProject()) {
        QMessageBox::information(m_projectTreeWidget, QStringLiteral("无法退出"),
                                 QStringLiteral("请先结束正在运行的网格或求解任务。"));
        return;
    }
    if (m_settingWidget) {
        auto* page = qobject_cast<BasePage*>(m_settingWidget->getStackedWidget()->currentWidget());
        if (page && !page->canLeave()) return;
    }
    saveProject();
    if (!m_projectTempFolder.isEmpty() && !m_lastSaveSucceeded) {
        QMessageBox::warning(m_projectTreeWidget, QStringLiteral("保存失败"),
                             QStringLiteral("工程尚未成功保存，请检查后再退出。"));
        return;
    }
    QCoreApplication::quit(); // emits aboutToQuit, allowing safe cache cleanup
}

bool ProjectManager::isHaveProject()
{
    // Legacy implementation always returned true, even before a project was
    // created. This must track an actual active project, not just a UI window.
    return m_rootNode != nullptr && !m_projectTempFolder.isEmpty()
        && QDir(m_projectTempFolder).exists();
}

void ProjectManager::onImportGeomAct()
{
	/*const QString type = "gemo";
	QString name = "几何导入";
	PreProcessingService *preProcessingService =
	ServiceRegistry::instance().getService<PreProcessingService>(); BasePage* page
	= preProcessingService->newGeometryImportWidget(); treeChildFactory(type,
	page, name);*/
}

void ProjectManager::onCuboidGemoAct()
{
	/*const QString type = "gemo";
	QString name = "长方体";
	PreProcessingService *preProcessingService =
	ServiceRegistry::instance().getService<PreProcessingService>(); BasePage* page
	= preProcessingService->newGeometryBoxWidget(); treeChildFactory(type, page,
	name);*/
}

void ProjectManager::onSphereGemoAct()
{
	/*const QString type = "gemo";
	QString name = "球体";
	PreProcessingService *preProcessingService =
	ServiceRegistry::instance().getService<PreProcessingService>(); BasePage* page
	= preProcessingService->newGeometrySphereWidget(); treeChildFactory(type,
	page, name);*/
}

void ProjectManager::onCurvedSurfaceGridAct()
{
	/*const QString type = "grid";
	QString name = "二维曲面网格";
	PreProcessingService *preProcessingService =
	ServiceRegistry::instance().getService<PreProcessingService>(); BasePage* page
	= preProcessingService->newTetrahedronGridWidget(); treeChildFactory(type,
	page, name);*/
}

void ProjectManager::onEntityGridAct()
{
	/*const QString type = "grid";
	QString name = "三维实体网格";
	PreProcessingService *preProcessingService =
	ServiceRegistry::instance().getService<PreProcessingService>(); BasePage* page
	= preProcessingService->newHexahedronGridWidget(); treeChildFactory(type,
	page, name);*/
}

bool ProjectManager::removeDir(QString dirPath)
{
    QDir dir(dirPath);
    if (!dir.exists()) return true;
    // QDir::AllEntries without Hidden/System previously skipped files and
    // rmpath silently failed, leaving 'overwrite' looking unresponsive.
    return dir.removeRecursively();
}

bool ProjectManager::createProjectFilesFolder(const QString& projectPath,
	const QString& projectName,
	bool askOverwrite)
{
	if (projectPath.isEmpty() || projectName.isEmpty())
	{
		return false;
	}

	const QString tempPath = QDir(projectPath).filePath(projectName);

	QDir dir(tempPath);
	if (dir.exists())
	{
		if (askOverwrite)
		{
			const auto ret =
				QMessageBox::question(nullptr, tr("项目目录已存在"),
					tr("目录已存在：%1\n是否覆盖原有项目文件？").arg(tempPath),
					QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
			if (ret != QMessageBox::Yes)
			{
				return false;
			}
			if (!removeDir(tempPath))
			{
				return false;
			}
		}
		else
		{
			if (!dir.mkpath(dir.filePath("PREP")))
			{
				return false;
			}
			return true;
		}
	}

	if (!QDir().mkpath(tempPath))
	{
		return false;
	}

	QDir projectDir(tempPath);
	if (!projectDir.mkpath(QStringLiteral("PREP")))
	{
		return false;
	}

	return true;
}

bool ProjectManager::writeProjectManifest() const
{
	if (m_projectEnginePath.isEmpty())
		return false;

	QSaveFile file(m_projectEnginePath);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
		return false;

	QXmlStreamWriter xml(&file);
	xml.setAutoFormatting(true);
	xml.writeStartDocument();
	xml.writeStartElement("SmartCAEProject");
	xml.writeAttribute("version", "1.0");
	xml.writeTextElement("Name", m_projectName);

	xml.writeStartElement("ProjectFiles");
	xml.writeTextElement("PreProcessing", PublicConstants::kPreProcessingProjectFileName);
	xml.writeTextElement("PostProcessing", PublicConstants::kPostProcessingProjectFileName);
	xml.writeTextElement("Mesh", PublicConstants::kMeshProjectFileName);
	xml.writeTextElement("Material", PublicConstants::kMaterialProjectFileName);
	xml.writeTextElement("Solver", PublicConstants::kSolverProjectFileName);
	xml.writeTextElement("Surrogate", PublicConstants::kSurrogateProjectFileName);

	xml.writeEndElement();

	xml.writeStartElement("GlobalValues");
	const QVariant meshDim = PublicVariables::instance().get(PublicConstants::kMeshDimension);
	if (meshDim.isValid())
	{
		xml.writeStartElement("Value");
		xml.writeAttribute("key", PublicConstants::kMeshDimension);
		xml.writeAttribute("type", "int");
		xml.writeCharacters(meshDim.toString());
		xml.writeEndElement();
	}
    xml.writeStartElement("Value");
    xml.writeAttribute("key", ProjectLengthUnit::key());
    xml.writeAttribute("type", "string");
    xml.writeCharacters(ProjectLengthUnit::current());
    xml.writeEndElement();
    xml.writeStartElement("Value");
    xml.writeAttribute("key", ProjectLengthUnit::systemVersionKey());
    xml.writeAttribute("type", "int");
    xml.writeCharacters(QString::number(ProjectLengthUnit::usesMetreNativeGeometry() ? 1 : 0));
    xml.writeEndElement();
	xml.writeEndElement();

	xml.writeEndElement();
	xml.writeEndDocument();
    return !xml.hasError() && file.commit();
}

bool ProjectManager::readProjectManifest(const QString& manifestPath, QString* projectName,
	QVariantMap* globalValues, QString* errorMessage) const
{
	if (!projectName || !globalValues)
	{
		if (errorMessage)
			*errorMessage = QStringLiteral("Invalid manifest output arguments.");
		return false;
	}

	QFile file(manifestPath);
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		if (errorMessage)
			*errorMessage = file.errorString();
		return false;
	}

	QString parsedName;
	QVariantMap parsedValues;
	QSet<QString> parsedKeys;
	QXmlStreamReader xml(&file);
	if (!xml.readNextStartElement() || xml.name() != QStringLiteral("SmartCAEProject"))
	{
		if (errorMessage)
			*errorMessage = QStringLiteral("Root element must be SmartCAEProject.");
		return false;
	}

	while (xml.readNextStartElement())
	{
		if (xml.name() == QStringLiteral("Name"))
		{
			parsedName = xml.readElementText().trimmed();
		}
		else if (xml.name() == QStringLiteral("GlobalValues"))
		{
			while (xml.readNextStartElement())
			{
				if (xml.name() != QStringLiteral("Value"))
				{
					xml.skipCurrentElement();
					continue;
				}

				const auto attrs = xml.attributes();
				const QString key = attrs.value(QStringLiteral("key")).toString().trimmed();
				const QString type = attrs.value(QStringLiteral("type")).toString().trimmed();
				// post_scalar was written by older releases but had no registered
				// owner or reader. Accept and discard it for project compatibility.
				if (key == QString::fromLatin1(PublicConstants::kValuePostScalar))
				{
					if (type != QStringLiteral("string"))
					{
						if (errorMessage)
							*errorMessage = QStringLiteral("Legacy key '%1' must have type string.")
								.arg(key);
						return false;
					}
					xml.readElementText();
					continue;
				}
				const QString owner = manifestGlobalOwner(key);
				if (key.isEmpty() || owner.isEmpty())
				{
					if (errorMessage)
						*errorMessage = QStringLiteral("Unsupported manifest key '%1'.").arg(key);
					return false;
				}
				if (parsedKeys.contains(key))
				{
					if (errorMessage)
						*errorMessage = QStringLiteral("Duplicate manifest key '%1'.").arg(key);
					return false;
				}

				const QString text = xml.readElementText();
				QVariant value;
				if (key == QString::fromLatin1(PublicConstants::kMeshDimension))
				{
					if (type != QStringLiteral("int"))
					{
						if (errorMessage)
							*errorMessage = QStringLiteral("Manifest key '%1' must have type int.")
								.arg(key);
						return false;
					}
					bool ok = false;
					const int dimension = text.toInt(&ok);
					if (!ok || (dimension != 2 && dimension != 3))
					{
						if (errorMessage)
							*errorMessage = QStringLiteral("Manifest key '%1' must be 2 or 3.")
								.arg(key);
						return false;
					}
					value = dimension;
				}
                else if (key == ProjectLengthUnit::systemVersionKey())
                {
                    bool ok = false;
                    const int version = text.toInt(&ok);
                    if (type != QStringLiteral("int") || !ok || (version != 0 && version != 1))
                    {
                        if (errorMessage)
                            *errorMessage = QStringLiteral("Invalid project length system version '%1'.").arg(text);
                        return false;
                    }
                    value = version;
                }
                else if (key == ProjectLengthUnit::key())
                {
                    if (type != QStringLiteral("string") || !ProjectLengthUnit::isSupported(text))
                    {
                        if (errorMessage)
                            *errorMessage = QStringLiteral("Invalid project coordinate unit '%1'.").arg(text);
                        return false;
                    }
                    value = text;
                }
				else
				{
					if (errorMessage)
						*errorMessage = QStringLiteral("Unsupported manifest key '%1'.").arg(key);
					return false;
				}

				parsedKeys.insert(key);
				parsedValues.insert(key, value);
			}
		}
		else
		{
			xml.skipCurrentElement();
		}
	}
	// Consume the remainder so trailing malformed content or a second root
	// element cannot be mistaken for a valid project manifest.
	while (!xml.atEnd())
		xml.readNext();

	if (xml.hasError())
	{
		if (errorMessage)
			*errorMessage = xml.errorString();
		return false;
	}
	if (parsedName == QStringLiteral(".") || parsedName == QStringLiteral("..") ||
		parsedName.contains(QLatin1Char('/')) || parsedName.contains(QLatin1Char('\\')))
	{
		if (errorMessage)
			*errorMessage = QStringLiteral("Project name contains a path component.");
		return false;
	}

	*projectName = parsedName;
	*globalValues = parsedValues;
	if (errorMessage)
		errorMessage->clear();
	return true;
}

bool ProjectManager::saveAllProModelData(const QString& fileName)
{
	saveProjectTreeXml();
	const bool isok = false; // Saving a compressed project is not implemented here.
	if (!isok)
	{
		qDebug() << "smproj save failed!!!";
	}
	return isok;
}

void ProjectManager::saveProjectTreeXml()
{
	// QString xmlPath = m_projectTreeWidget->getProjectTreeXmlPath();
	// QFile file(xmlPath);

	//
	// 参数定义
	//    GlobalParameterService *globalParameterService =
	//    ServiceRegistry::instance().getService<GlobalParameterService>();
	//    globalParameterService->saveProject();

	//    //材料
	//    MaterialManagerService *materialManagerService =
	//    ServiceRegistry::instance().getService<MaterialManagerService>();
	//    materialManagerService->saveProject();

	// m_projectTreeWidget->saveTreeStructure(file);
}

void ProjectManager::onDeletePageSig(const QString& uuid)
{
	//// todo 页面发出信号 删除各自子模块的内容（注意：需要uuid匹配上才可以删除）
	// PreProcessingService *preProcessingService =
	// ServiceRegistry::instance().getService<PreProcessingService>();
	// preProcessingService->deletePage(uuid);
}
