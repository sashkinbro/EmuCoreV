// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.detail

import com.sbro.emucorev.data.DeviceMarketName
import android.app.Activity
import android.app.ActivityManager
import android.app.Application
import android.content.Context
import android.os.Build
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.google.firebase.auth.FirebaseAuth
import com.google.firebase.firestore.ListenerRegistration
import com.sbro.emucorev.R
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.core.MobileSocNameMapper
import com.sbro.emucorev.data.CommentRatingSummary
import com.sbro.emucorev.data.GameComment
import com.sbro.emucorev.data.GameCommentDeviceInfo
import com.sbro.emucorev.data.GameCommentsRepository
import com.sbro.emucorev.data.PlayerAccount
import com.sbro.emucorev.data.PlayerProfileRepository
import com.sbro.emucorev.data.InstalledGameRepository
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.data.EcvCompatibilityRepository
import com.sbro.emucorev.data.EcvCompatibilityDataset
import com.sbro.emucorev.data.EcvCompatibilityUiRun
import com.sbro.emucorev.data.VitaCatalogDetails
import com.sbro.emucorev.data.VitaCatalogRepository
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

data class GameDetailUiState(
    val isLoading: Boolean = true,
    val game: InstalledVitaGame? = null,
    val catalogEntry: VitaCatalogDetails? = null,
    val compatibility: List<EcvCompatibilityUiRun> = emptyList(),
    val isCatalogAvailable: Boolean = false,
    /** The website's id for this game's comments; null when the game has no catalog match. */
    val commentsGameId: String? = null,
    val comments: List<GameComment> = emptyList(),
    val isCommentsLoading: Boolean = false,
    val commentsLoadFailed: Boolean = false,
    val ratingSummary: CommentRatingSummary? = null,
    val account: PlayerAccount? = null,
    val isCommentSubmitting: Boolean = false,
    val commentSubmitError: String? = null,
    val isAuthLoading: Boolean = false,
    val authMessageRes: Int? = null,
    val authError: String? = null
)

class GameDetailViewModel(application: Application) : AndroidViewModel(application) {

    private val installedRepository = InstalledGameRepository()
    private val catalogRepository = VitaCatalogRepository(application)
    private val compatibilityRepository = EcvCompatibilityRepository(application)
    private val commentsRepository = GameCommentsRepository()
    private val auth = FirebaseAuth.getInstance()
    private val profileRepository by lazy { PlayerProfileRepository(application) }
    private var loadedKey: String? = null
    private var commentsRegistration: ListenerRegistration? = null
    private val authListener = FirebaseAuth.AuthStateListener { firebaseAuth ->
        val user = firebaseAuth.currentUser
        _uiState.update { state ->
            state.copy(
                account = user?.let {
                    PlayerAccount(
                        uid = it.uid,
                        email = it.email,
                        displayName = it.displayName ?: it.email?.substringBefore('@') ?: "Player",
                        photoURL = it.photoUrl?.toString()
                    )
                }
            )
        }
    }

    private val _uiState = MutableStateFlow(GameDetailUiState())
    val uiState: StateFlow<GameDetailUiState> = _uiState.asStateFlow()

    init {
        auth.addAuthStateListener(authListener)
    }

    fun load(titleId: String?, igdbId: Long?) {
        if (titleId.isNullOrBlank() && igdbId == null) {
            _uiState.update { GameDetailUiState(isLoading = false, account = it.account) }
            return
        }
        val loadKey = "title=${titleId.orEmpty()}|igdb=${igdbId ?: -1L}"
        if (loadedKey == loadKey && (_uiState.value.isLoading || _uiState.value.game != null || _uiState.value.catalogEntry != null)) {
            return
        }
        loadedKey = loadKey
        val context = getApplication<Application>()
        viewModelScope.launch(Dispatchers.IO) {
            _uiState.update { GameDetailUiState(isLoading = true, account = it.account) }
            val hasCatalog = catalogRepository.hasCatalog()
            val game = titleId?.let { installedRepository.findByTitleId(context, it) }
            val rawCatalogEntry = when {
                hasCatalog && igdbId != null -> catalogRepository.getDetails(igdbId)
                hasCatalog && game != null -> game.title.let(catalogRepository::findBestMatchDetails)
                else -> null
            }
            val compatibilitySnapshot = compatibilityRepository.load()
            // An installed title's unknown result must not inherit another region/catalog serial.
            val compatibility = detailCompatibilityRows(compatibilitySnapshot, titleId, rawCatalogEntry?.serials.orEmpty())
            val catalogEntry = rawCatalogEntry?.copy(
                compatibility = compatibilitySnapshot.rowsFor(rawCatalogEntry.serials)
            )
            val commentsGameId = catalogEntry?.igdbId?.let(GameCommentsRepository::gameIdFor)
            _uiState.update {
                GameDetailUiState(
                    isLoading = false,
                    game = game,
                    catalogEntry = catalogEntry,
                    compatibility = compatibility,
                    isCatalogAvailable = hasCatalog,
                    commentsGameId = commentsGameId,
                    isCommentsLoading = commentsGameId != null,
                    account = it.account
                )
            }
            withContext(Dispatchers.Main) { startComments(commentsGameId) }
        }
    }

    private fun startComments(gameId: String?) {
        commentsRegistration?.remove()
        commentsRegistration = null
        if (gameId == null) return
        commentsRegistration = commentsRepository.observeComments(
            gameId = gameId,
            onUpdate = { comments ->
                if (_uiState.value.commentsGameId != gameId) return@observeComments
                _uiState.update { it.copy(comments = comments, isCommentsLoading = false, commentsLoadFailed = false) }
            },
            onError = {
                if (_uiState.value.commentsGameId != gameId) return@observeComments
                _uiState.update { it.copy(comments = emptyList(), isCommentsLoading = false, commentsLoadFailed = true) }
            }
        )
        loadRatingSummary(gameId)
    }

    private fun loadRatingSummary(gameId: String) {
        viewModelScope.launch {
            val summary = runCatching { commentsRepository.fetchRatingSummary(gameId) }
                .onFailure { android.util.Log.w(TAG, "Rating summary unavailable", it) }
                .getOrNull()
            if (_uiState.value.commentsGameId == gameId) {
                _uiState.update { it.copy(ratingSummary = summary) }
            }
        }
    }

    fun submitComment(rating: Int, text: String) {
        val gameId = _uiState.value.commentsGameId ?: return
        viewModelScope.launch {
            _uiState.update { it.copy(isCommentSubmitting = true, commentSubmitError = null) }
            runCatching {
                commentsRepository.addComment(gameId = gameId, rating = rating, text = text, device = buildDeviceInfo())
            }.onSuccess {
                _uiState.update { it.copy(isCommentSubmitting = false, commentSubmitError = null) }
                loadRatingSummary(gameId)
            }.onFailure { error ->
                _uiState.update {
                    it.copy(isCommentSubmitting = false, commentSubmitError = error.localizedMessage ?: "Could not post comment.")
                }
            }
        }
    }

    fun clearCommentSubmitError() {
        _uiState.update { it.copy(commentSubmitError = null) }
    }

    fun signIn(email: String, password: String) =
        runAuthAction(R.string.profile_signed_in) { profileRepository.signIn(email, password) }

    fun createAccount(email: String, password: String, displayName: String) =
        runAuthAction(R.string.profile_account_created) { profileRepository.createAccount(email, password, displayName) }

    fun signInWithGoogle(activity: Activity) =
        runAuthAction(R.string.profile_signed_in) { profileRepository.signInWithGoogle(activity) }

    fun sendPasswordReset(email: String) =
        runAuthAction(R.string.profile_password_reset_sent) { profileRepository.sendPasswordReset(email) }

    fun clearAuthMessages() {
        _uiState.update { it.copy(authMessageRes = null, authError = null) }
    }

    private fun runAuthAction(successMessage: Int, action: suspend () -> Unit) {
        viewModelScope.launch {
            _uiState.update { it.copy(isAuthLoading = true, authMessageRes = null, authError = null) }
            runCatching { action() }
                .onSuccess {
                    // A cancelled Google picker returns without an account: no "signed in" toast then.
                    val shown = successMessage.takeIf {
                        it == R.string.profile_password_reset_sent || auth.currentUser != null
                    }
                    _uiState.update { it.copy(isAuthLoading = false, authMessageRes = shown) }
                }
                .onFailure { error ->
                    _uiState.update { it.copy(isAuthLoading = false, authError = error.localizedMessage ?: "Something went wrong.") }
                }
        }
    }

    private fun buildDeviceInfo(): GameCommentDeviceInfo {
        val app = getApplication<Application>()
        val memoryInfo = ActivityManager.MemoryInfo()
        (app.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager)?.getMemoryInfo(memoryInfo)
        val totalRamGb = if (memoryInfo.totalMem > 0L) {
            String.format(java.util.Locale.US, "%.1f GB", memoryInfo.totalMem.toDouble() / (1024.0 * 1024.0 * 1024.0))
        } else {
            ""
        }
        val brand = Build.BRAND.orEmpty()
        val model = Build.MODEL.orEmpty()
        return GameCommentDeviceInfo(
            phoneBrand = brand,
            phoneId = Build.DEVICE.orEmpty().ifBlank { Build.ID.orEmpty() },
            phoneModel = model,
            phoneName = DeviceMarketName.current,
            phoneCpu = MobileSocNameMapper.currentDeviceName(),
            phoneRam = totalRamGb
        )
    }

    override fun onCleared() {
        auth.removeAuthStateListener(authListener)
        commentsRegistration?.remove()
    }

    fun deleteInstalledGame(titleId: String, onComplete: (Boolean) -> Unit) {
        val context = getApplication<Application>()
        viewModelScope.launch(Dispatchers.IO) {
            val deleted = installedRepository.deleteByTitleId(context, titleId)
            if (deleted) {
                loadedKey = null
                InstallStateBus.notifyCompleted()
            }
            withContext(Dispatchers.Main) {
                onComplete(deleted)
            }
        }
    }
}

private const val TAG = "GameDetailViewModel"

/** Title ID presence is authoritative, even if absent from the reviewed dataset. */
internal fun detailCompatibilityRows(
    dataset: EcvCompatibilityDataset,
    installedTitleId: String?,
    catalogSerials: List<String>
): List<EcvCompatibilityUiRun> = dataset.rowsFor(
    if (installedTitleId != null) listOf(installedTitleId) else catalogSerials
)
