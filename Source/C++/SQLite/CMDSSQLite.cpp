//----------------------------------------------------------------------------------------------------------------------
//	CMDSSQLite.cpp			©2021 Stevo Brock	All rights reserved.
//----------------------------------------------------------------------------------------------------------------------

#include "CMDSSQLite.h"

#include "CMDSSQLiteDatabaseManager.h"
#include "CMDSSQLiteDocumentBacking.h"
#include "CThread.h"
#include "TBatchQueue.h"
#include "TLockingDictionary.h"
#include "TMDSBatch.h"
#include "TMDSCollection.h"
#include "TMDSDocumentBackingCache.h"

//----------------------------------------------------------------------------------------------------------------------
// MARK: Types

typedef	CMDSSQLiteDatabaseManager::AssociationInfo			DMAssociationInfo;
typedef	CMDSSQLiteDatabaseManager::CacheInfo				DMCacheInfo;
typedef	CMDSSQLiteDatabaseManager::CacheValueInfo			DMCacheValueInfo;
typedef	CMDSSQLiteDatabaseManager::CollectionInfo			DMCollectionInfo;
typedef	CMDSSQLiteDatabaseManager::DocumentContentInfo		DMDocumentContentInfo;
typedef	CMDSSQLiteDatabaseManager::DocumentInfo				DMDocumentInfo;
typedef	CMDSSQLiteDatabaseManager::IDArray					DMIDArray;
typedef	CMDSSQLiteDatabaseManager::IndexInfo				DMIndexInfo;
typedef	CMDSSQLiteDatabaseManager::ValueInfoByID			DMValueInfoByID;

typedef	TMDSBatch<I<CMDSSQLiteDocumentBacking> >			MDSBatch;
typedef	MDSBatch::DocumentInfo								MDSBatchDocumentInfo;
typedef	TNDictionary<MDSBatchDocumentInfo>					MDSBatchDocumentInfoByDocumentID;
typedef	TDictionary<MDSBatchDocumentInfoByDocumentID>		MDSBatchDocumentInfoByDocumentIDByDocumentType;
typedef	TMDSCache<SInt64, DMValueInfoByID>					MDSCache;
typedef	TMDSCollection<SInt64, DMIDArray >					MDSCollection;
typedef	TVResult<I<CMDSSQLiteDocumentBacking> >				MDSDocumentBackingResult;
typedef	TNDictionary<CMDSDocument::UpdateInfo>				MDSDocumentUpdateByDocumentID;
typedef	TMDSIndex<SInt64>									MDSIndex;
typedef	TMDSUpdateInfo<SInt64>								MDSUpdateInfo;
typedef	TBatchQueue<MDSUpdateInfo, TNArray<MDSUpdateInfo> >	MDSUpdateInfoBatchQueue;
typedef	TBatchQueue<SInt64, TNumberArray<SInt64> >			MDSRemoveBatchQueue;

//----------------------------------------------------------------------------------------------------------------------
// MARK: - CMDSSQLite::Internals

class CMDSSQLite::Internals {
	public:
		struct BatchInfo {
			public:
																			BatchInfo(Internals& internals,
																					const MDSBatch& batch) :
																				mInternals(internals), mBatch(batch)
																				{}

						Internals&											getInternals() const
																				{ return mInternals; }
				const	MDSBatch&											getBatch() const
																				{ return mBatch; }

						TNArray<I<CMDSDocument> >&							getCreatedDocuments()
																				{ return mCreatedDocuments; }
						CMDSDocument::UpdatedNotificationInfos&				getUpdatedNotificationInfos()
																				{ return mUpdatedNotificationInfos; }
						CMDSDocument::AttachmentNotificationInfos&			getAttachmentCreatedNotificationInfos()
																				{ return
																						mAttachmentCreatedNotificationInfos; }
						CMDSDocument::AttachmentNotificationInfos&			getAttachmentUpdatedNotificationInfos()
																				{ return
																						mAttachmentUpdatedNotificationInfos; }
						CMDSDocument::AttachmentRemovedNotificationInfos&	getAttachmentRemovedNotificationInfos()
																				{ return
																						mAttachmentRemovedNotificationInfos; }

			private:
						Internals&											mInternals;
				const	MDSBatch&											mBatch;

						TNArray<I<CMDSDocument> >							mCreatedDocuments;
						CMDSDocument::UpdatedNotificationInfos				mUpdatedNotificationInfos;
						CMDSDocument::AttachmentNotificationInfos			mAttachmentCreatedNotificationInfos;
						CMDSDocument::AttachmentNotificationInfos			mAttachmentUpdatedNotificationInfos;
						CMDSDocument::AttachmentRemovedNotificationInfos	mAttachmentRemovedNotificationInfos;
		};

	public:
		struct DocumentCreateInfo {
															DocumentCreateInfo(Internals& internals,
																	const CMDSDocument::InfoForNew& documentInfoForNew,
																	const TArray<CMDSDocument::CreateInfo>&
																			documentCreateInfos,
																	TNArray<CMDSDocument::CreateResultInfo>&
																			documentCreateResultInfos) :
																mInternals(internals),
																		mDocumentInfoForNew(documentInfoForNew),
																		mDocumentCreateInfos(documentCreateInfos),
																		mDocumentCreateResultInfos(
																				documentCreateResultInfos)
																{}

						Internals&							getInternals() const
																{ return mInternals; }
				const	CMDSDocument::InfoForNew&			getDocumentInfoForNew() const
																{ return mDocumentInfoForNew; }
				const	TArray<CMDSDocument::CreateInfo>&	getDocumentCreateInfos() const
																{ return mDocumentCreateInfos; }

						void								add(const CMDSDocument::CreateResultInfo&
																	documentCreateResultInfo)
																{ mDocumentCreateResultInfos +=
																		documentCreateResultInfo; }

			private:
						Internals&									mInternals;
				const	CMDSDocument::InfoForNew&					mDocumentInfoForNew;
				const	TArray<CMDSDocument::CreateInfo>&			mDocumentCreateInfos;
						TNArray<CMDSDocument::CreateResultInfo>&	mDocumentCreateResultInfos;
		};

	public:
		struct DocumentBackingDocumentIDsIterateInfo {
			public:
							DocumentBackingDocumentIDsIterateInfo(const CMDSDocument::Info& documentInfo,
									CMDSDocumentStorage& documentStorage, TNArray<CString>& documentIDs,
									bool activeOnly, CMDSDocument::Proc proc, void* procUserData) :
								mDocumentIDs(documentIDs),
										mDocumentInfo(documentInfo), mDocumentStorage(documentStorage),
										mActiveOnly(activeOnly), mProc(proc), mProcUserData(procUserData)
								{}
							DocumentBackingDocumentIDsIterateInfo(TNArray<CMDSDocument::FullInfo>& documentFullInfos,
									TNArray<CString>& documentIDs) :
								mDocumentIDs(documentIDs),
										mActiveOnly(false), mProc(nil), mProcUserData(nil),
										mDocumentFullInfos(documentFullInfos)
								{}

				OV<SError>	processX(const I<CMDSSQLiteDocumentBacking>& documentBacking) const
								{
									// Check how to process
									if (mProc != nil) {
										// Check active
										if (!mActiveOnly || documentBacking->getActive()) {
											// Call proc
											OV<SError>	error =
																mProc(
																		mDocumentInfo->create(
																				documentBacking->getDocumentID(),
																						*mDocumentStorage),
																		mProcUserData);
											ReturnErrorIfError(error);
										}
									} else
										// Add to array
										mDocumentFullInfos->add(documentBacking->getDocumentFullInfo());

									// Update
									mDocumentIDs -= documentBacking->getDocumentID();

									return OV<SError>();
								}

			private:
				TNArray<CString>&						mDocumentIDs;

				OR<const CMDSDocument::Info>			mDocumentInfo;
				OR<CMDSDocumentStorage>					mDocumentStorage;
				bool									mActiveOnly;
				CMDSDocument::Proc						mProc;
				void*									mProcUserData;

				OR<TNArray<CMDSDocument::FullInfo> >	mDocumentFullInfos;
		};

	public:
		struct DocumentBackingSinceRevisionIterateInfo {
							DocumentBackingSinceRevisionIterateInfo(const CMDSDocument::Info& documentInfo,
									CMDSDocumentStorage& documentStorage, CMDSDocument::Proc proc, void* procUserData) :
								mDocumentInfo(documentInfo), mDocumentStorage(documentStorage), mProc(proc),
										mProcUserData(procUserData)
								{}

				OV<SError>	processX(const CString& documentID) const
								{ return mProc(mDocumentInfo.create(documentID, mDocumentStorage), mProcUserData); }

			private:
				const	CMDSDocument::Info&		mDocumentInfo;
						CMDSDocumentStorage&	mDocumentStorage;
						CMDSDocument::Proc		mProc;
						void*					mProcUserData;
		};

	public:
		struct DocumentUpdateInfo {
			public:
																DocumentUpdateInfo(Internals& internals,
																		const CString& documentType,
																		const TArray<CMDSDocument::UpdateInfo>&
																				documentUpdateInfos,
																		TNArray<CMDSDocument::FullInfo>&
																				documentFullInfos,
																		CMDSDocument::UpdatedNotificationInfos&
																				updatedNotificationInfos) :
																	mInternals(internals), mDocumentType(documentType),
																			mDocumentUpdateInfos(documentUpdateInfos),
																			mDocumentFullInfos(documentFullInfos),
																			mUpdatedNotificationInfos(
																					updatedNotificationInfos)
																	{}

						Internals&								getInternals() const
																	{ return mInternals; }
				const	CString&								getDocumentType() const
																	{ return mDocumentType; }
				const	TArray<CMDSDocument::UpdateInfo>&		getDocumentUpdateInfos() const
																	{ return mDocumentUpdateInfos; }
						TNArray<CMDSDocument::FullInfo>&		getDocumentFullInfos() const
																	{ return mDocumentFullInfos; }
						CMDSDocument::UpdatedNotificationInfos&	getUpdatedNotificationInfos() const
																	{ return mUpdatedNotificationInfos; }

			private:
						Internals&								mInternals;
				const	CString&								mDocumentType;
				const	TArray<CMDSDocument::UpdateInfo>&		mDocumentUpdateInfos;
						TNArray<CMDSDocument::FullInfo>&		mDocumentFullInfos;
						CMDSDocument::UpdatedNotificationInfos&	mUpdatedNotificationInfos;
		};

	public:
		struct UpdatesInfo {

												UpdatesInfo(const TArray<MDSUpdateInfo>& updateInfos,
														const DMIDArray& removedIDs) :
													mUpdateInfos(updateInfos), mRemovedIDs(removedIDs)
													{}
												UpdatesInfo(const TArray<MDSUpdateInfo>& updateInfos) :
													mUpdateInfos(updateInfos), mRemovedIDs(TNumberArray<SInt64>())
													{}
												UpdatesInfo(const DMIDArray& removedIDs) :
													mUpdateInfos(TNArray<MDSUpdateInfo>()), mRemovedIDs(removedIDs)
													{}
												UpdatesInfo(const UpdatesInfo& other) :
													mUpdateInfos(other.mUpdateInfos), mRemovedIDs(other.mRemovedIDs)
													{}

				const	TArray<MDSUpdateInfo>&	getUpdateInfos() const
													{ return mUpdateInfos; }
				const	DMIDArray&				getRemovedIDs() const
													{ return mRemovedIDs; }

			private:
				TArray<MDSUpdateInfo>	mUpdateInfos;
				DMIDArray				mRemovedIDs;
		};

	private:
		struct Info {
			public:
									Info(Internals& internals, const CString& documentType) :
										mInternals(internals), mDocumentType(documentType)
										{}

						Internals&	getInternals() const
										{ return mInternals; }
				const	CString&	getDocumentType() const
										{ return mDocumentType; }

			private:
						Internals&	mInternals;
				const	CString&	mDocumentType;
		};

	private:
		struct KeyAndDocumentInfo {
										KeyAndDocumentInfo(const CString& key, const DMDocumentInfo& documentInfo) :
											mKey(key), mDocumentInfo(documentInfo)
											{}
										KeyAndDocumentInfo(const KeyAndDocumentInfo& other) :
											mKey(other.mKey), mDocumentInfo(other.mDocumentInfo)
											{}

				const	CString&		getKey() const
											{ return mKey; }
				const	DMDocumentInfo&	getDocumentInfo() const
											{ return mDocumentInfo; }

			private:
				CString			mKey;
				DMDocumentInfo	mDocumentInfo;
		};

	private:
		struct ProcessDocumentUpdateInfo {
			public:
																ProcessDocumentUpdateInfo(Internals& internals,
																		const CString& documentType,
																		TNArray<CMDSDocument::FullInfo>&
																				documentFullInfos,
																		const MDSDocumentUpdateByDocumentID&
																				documentUpdateByDocumentID,
																		MDSUpdateInfoBatchQueue& updateInfoBatchQueue,
																		MDSRemoveBatchQueue& removeBatchQueue,
																		CMDSDocument::UpdatedNotificationInfos&
																				updatedNotificationInfos) :
																	mInternals(internals), mDocumentType(documentType),
																			mDocumentInfo(
																					mInternals
																							.mDocumentStorage
																							.documentCreateInfo(
																							mDocumentType)),
																			mDocumentFullInfos(documentFullInfos),
																			mDocumentUpdateInfoByDocumentID(
																					documentUpdateByDocumentID),
																			mUpdateInfoBatchQueue(updateInfoBatchQueue),
																			mRemoveBatchQueue(removeBatchQueue),
																			mUpdatedNotificationInfos(
																					updatedNotificationInfos)
																	{}

						Internals&								getInternals() const
																	{ return mInternals; }
				const	CString&								getDocumentType() const
																	{ return mDocumentType; }
				const	CMDSDocument::UpdateInfo&				getDocumentUpdateInfo(const CString& documentID) const
																	{ return *mDocumentUpdateInfoByDocumentID[
																			documentID]; }

						I<CMDSDocument>							documentCreate(const CString& documentID)
																	{ return mDocumentInfo.create(documentID,
																			mInternals.mDocumentStorage); }
						void									update(const I<CMDSDocument>& document, UInt32 revision,
																		SInt64 id,
																		const TSet<CString> changedProperties)
																	{ mUpdateInfoBatchQueue.add(
																			MDSUpdateInfo(document, revision, id,
																					changedProperties)); }
						void									remove(SInt64 id)
																	{ mRemoveBatchQueue.add(id); }
						void									add(const CMDSDocument::FullInfo& documentFullInfo)
																	{ mDocumentFullInfos += documentFullInfo; }

						CMDSDocument::UpdatedNotificationInfos&	getUpdatedNotificationInfos() const
																	{ return mUpdatedNotificationInfos; }
						void									notifyRemoved(const CString& documentID)
																	{
																		// Check if anybody is listening
																		CMDSDocumentStorage::DocumentRemovedCallbacks
																				documentRemovedCallbacks =
																						mInternals.mDocumentStorage
																								.documentRemovedCallbacks(
																										mDocumentType);
																		if (documentRemovedCallbacks.isEmpty())
																			return;

																		// Create document
																		I<CMDSDocument>	document =
																								mDocumentInfo.create(
																										documentID,
																										mInternals
																												.mDocumentStorage);

																		// Call document removed procs
																		for (TArray<CMDSDocument::RemovedCallback>::Iterator
																						iterator =
																								documentRemovedCallbacks
																										.getIterator();
																				iterator; iterator++)
																			// Call proc
																			iterator->notify(document);
																	}

			private:
						Internals&								mInternals;
				const	CString&								mDocumentType;
				const	CMDSDocument::Info&						mDocumentInfo;
						TNArray<CMDSDocument::FullInfo>&		mDocumentFullInfos;
				const	MDSDocumentUpdateByDocumentID&			mDocumentUpdateInfoByDocumentID;
						MDSUpdateInfoBatchQueue&				mUpdateInfoBatchQueue;
						MDSRemoveBatchQueue&					mRemoveBatchQueue;

						CMDSDocument::UpdatedNotificationInfos&	mUpdatedNotificationInfos;
		};

	private:
		struct UpdatesInfoBuilder {

											UpdatesInfoBuilder(CMDSDocumentStorage& documentStorage,
													const CMDSDocument::Info& documentInfo,
													const OR<I<MDSBatch> >& batch) :
												mDocumentStorage(documentStorage), mDocumentInfo(documentInfo),
														mBatch(batch)
												{}

				const	OR<I<MDSBatch> >&	getBatch() const
												{ return mBatch; }

						void				addUpdateInfo(const I<CMDSSQLiteDocumentBacking>& documentBacking)
												{ mUpdateInfos +=
														MDSUpdateInfo(
																mDocumentInfo.create(documentBacking->getDocumentID(),
																		mDocumentStorage),
																documentBacking->getRevision(),
																documentBacking->getID()); }
						void				noteRemoved(const I<CMDSSQLiteDocumentBacking>& documentBacking)
												{ mRemovedIDs += documentBacking->getID(); }

						UpdatesInfo			getUpdatesInfo() const
												{ return UpdatesInfo(mUpdateInfos, mRemovedIDs); }

			private:
						CMDSDocumentStorage&	mDocumentStorage;
				const	CMDSDocument::Info&		mDocumentInfo;
						OR<I<MDSBatch> >		mBatch;

						TNArray<MDSUpdateInfo>	mUpdateInfos;
						DMIDArray				mRemovedIDs;
		};

	public:
											Internals(CMDSDocumentStorage& documentStorage, const CFolder& folder,
													const CString& name) :
												mDocumentStorage(documentStorage), mDatabaseManager(folder, name)
												{}

				OV<I<CMDSAssociation> >		associationGet(const CString& name)
												{
													// Check if have loaded
													const	OR<I<CMDSAssociation> >	association =
																							mAssociationByName[name];
													if (association.hasReference())
														// Have loaded
														return OV<I<CMDSAssociation> >(*association);

													// Check if have stored
													OV<DMAssociationInfo>	associationInfo =
																					mDatabaseManager.associationInfo(
																							name);
													if (associationInfo.hasValue()) {
														// Have stored
														I<CMDSAssociation>	association_(
																					new CMDSAssociation(name,
																							associationInfo->
																									getFromDocumentType(),
																							associationInfo->
																									getToDocumentType()));
														mAssociationByName.set(name, association_);

														return OV<I<CMDSAssociation> >(association_);
													}

													return OV<I<CMDSAssociation> >();
												}
				OV<SError>					associationIterateFrom(const I<CMDSAssociation>& association,
													const CString& fromDocumentID, UInt32 startIndex,
													const OV<UInt32>& count,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Setup
													OV<SError>	error;

													// Collect KeyAndDocumentInfos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfos;
													error =
															mDatabaseManager
																	.associationIterateDocumentInfosFrom(
																			association->getName(), fromDocumentID,
																			association->getFromDocumentType(),
																			association->getToDocumentType(), startIndex,
																			count,
																			DMDocumentInfo::ProcInfo(
																					(DMDocumentInfo::ProcInfo::Proc)
																							addDocumentInfoToKeyAndDocumentInfoArray,
																					&keyAndDocumentInfos));
													ReturnErrorIfError(error);

													// Iterate document backings
													return documentBackingsIterate(association->getToDocumentType(),
															keyAndDocumentInfos, documentBackingKeyProc, userData);
												}
				OV<SError>					associationIterateTo(const I<CMDSAssociation>& association,
													const CString& toDocumentID, UInt32 startIndex,
													const OV<UInt32>& count,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Setup
													OV<SError>	error;

													// Collect KeyAndDocumentInfos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfos;
													error =
															mDatabaseManager
																	.associationIterateDocumentInfosTo(
																			association->getName(), toDocumentID,
																			association->getToDocumentType(),
																			association->getFromDocumentType(), startIndex,
																			count,
																			DMDocumentInfo::ProcInfo(
																					(DMDocumentInfo::ProcInfo::Proc)
																							addDocumentInfoToKeyAndDocumentInfoArray,
																					&keyAndDocumentInfos));
													ReturnErrorIfError(error);

													// Iterate document backings
													return documentBackingsIterate(association->getFromDocumentType(),
															keyAndDocumentInfos, documentBackingKeyProc, userData);
												}

				OV<I<MDSCache> >			cacheGet(const CString& name)
												{
													// Check if have loaded
													const	OR<I<MDSCache> >	cache = mCacheByName[name];
													if (cache.hasReference())
														// Have loaded
														return OV<I<MDSCache> >(*cache);

													// Check if have stored
													OV<DMCacheInfo>	cacheInfo = mDatabaseManager.cacheInfo(name);
													if (cacheInfo.hasValue()) {
														// Have stored
														TNArray<SMDSCacheValueInfo>	cacheValueInfos;
														for (TArray<DMCacheValueInfo>::Iterator iterator =
																		cacheInfo->getCacheValueInfos().getIterator();
																iterator; iterator++)
															// Add
															cacheValueInfos +=
																	SMDSCacheValueInfo(
																			SMDSValueInfo(iterator->getName(),
																					iterator->getValueType()),
																			mDocumentStorage.documentValueInfo(
																					iterator->getSelector()));

														I<MDSCache>	cache_(
																			new MDSCache(name,
																					cacheInfo->getDocumentType(),
																					cacheInfo->getRelevantProperties(),
																					cacheValueInfos,
																					cacheInfo->getLastRevision()));
														mCacheByName.set(name, cache_);

														return OV<I<MDSCache> >(cache_);
													}

													return OV<I<MDSCache> >();
												}
				void						cacheUpdate(const I<MDSCache>& cache, const UpdatesInfo& updatesInfo)
												{
													// Update Cache
													MDSCache::UpdateResults	cacheUpdateResults =
																					cache->update(
																							updatesInfo
																									.getUpdateInfos());

													// Check if have updates
													if (cacheUpdateResults.getValueInfoByID().hasValue() ||
															!updatesInfo.getRemovedIDs().isEmpty())
														// Update database
														mDatabaseManager.cacheUpdate(cache->getName(),
																cacheUpdateResults.getValueInfoByID(),
																updatesInfo.getRemovedIDs(),
																cacheUpdateResults.getLastRevision());
												}

				OV<I<MDSCollection> >		collectionGet(const CString& name)
												{
													// Check if have loaded
													const	OR<I<MDSCollection> >	collection =
																							mCollectionByName[name];
													if (collection.hasReference())
														// Have loaded
														return OV<I<MDSCollection> >(*collection);

													// Check if have stored
													OV<DMCollectionInfo>	collectionInfo =
																					mDatabaseManager.collectionInfo(
																							name);
													if (collectionInfo.hasValue()) {
														// Have stored
														const	DocumentIsIncludedPerformerInfo&
																		documentIsIncludedPerformerInfo =
																				mDocumentStorage
																						.documentIsIncludedPerformerInfo(
																								collectionInfo->
																										getIsIncludedSelector());
														I<MDSCollection>	collection_(
																					new MDSCollection(name,
																							collectionInfo->
																									getDocumentType(),
																							collectionInfo->
																									getRelevantProperties(),
																							documentIsIncludedPerformerInfo
																									.getDocumentIsIncludedPerformer(),
																							collectionInfo->
																									getIsIncludedSelectorInfo(),
																							collectionInfo->
																									getLastRevision()));
														mCollectionByName.set(name, collection_);

														return OV<I<MDSCollection> >(collection_);
													}

													return OV<I<MDSCollection> >();
												}
				void						collectionIterate(const CString& name, const CString& documentType,
													UInt32 startIndex, const OV<UInt32>& count,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Collect KeyAndDocumentInfos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfos;
													mDatabaseManager.collectionIterateDocumentInfos(name, documentType,
															startIndex, count,
															DMDocumentInfo::ProcInfo(
																	(DMDocumentInfo::ProcInfo::Proc)
																			addDocumentInfoToKeyAndDocumentInfoArray,
																	&keyAndDocumentInfos));

													// Iterate document backings
													documentBackingsIterate(documentType, keyAndDocumentInfos,
															documentBackingKeyProc, userData);
												}
				void						collectionUpdate(const I<MDSCollection>& collection,
													const UpdatesInfo& updatesInfo)
												{
													// Update Collection
													MDSCollection::UpdateResults	collectionUpdateResults =
																							collection->update(
																									updatesInfo
																											.getUpdateInfos());

													// Check if have updates
													if (collectionUpdateResults.getIncludedIDs().hasValue() ||
															collectionUpdateResults.getNotIncludedIDs().hasValue() ||
															!updatesInfo.getRemovedIDs().isEmpty())
														// Update database
														mDatabaseManager.collectionUpdate(collection->getName(),
																collectionUpdateResults.getIncludedIDs(),
																OV<DMIDArray >(
																		DMIDArray(
																				collectionUpdateResults
																								.getNotIncludedIDs()
																								.getValue(DMIDArray()) +
																						updatesInfo.getRemovedIDs())),
																collectionUpdateResults.getLastRevision());
												}

				MDSDocumentBackingResult	documentBackingGet(const CString& documentType, const CString& documentID)
												{
													// Try to retrieve from cache
													OR<I<CMDSSQLiteDocumentBacking> >	documentBacking =
																								mDocumentBackingByDocumentID[
																										documentID];
													if (documentBacking.hasReference())
														return MDSDocumentBackingResult(*documentBacking);

													// Try to retrieve from database
													OV<I<CMDSSQLiteDocumentBacking> >	documentBackingValue;
													documentBackingsIterate(documentType, TSArray<CString>(documentID),
															(CMDSSQLiteDocumentBacking::KeyProc) storeDocumentBacking,
															&documentBackingValue);

													// Check results
													if (!documentBackingValue.hasValue())
														return MDSDocumentBackingResult(
																mDocumentStorage.getUnknownDocumentIDError(documentID));

													// Update cache
													mDocumentBackingByDocumentID.add(
															TSArray<I<CMDSSQLiteDocumentBacking> >(
																	*documentBackingValue));

													return MDSDocumentBackingResult(*documentBackingValue);
												}
				OV<SError>					documentBackingsIterate(const CString& documentType,
													const TArray<CString>& documentIDs,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Collect KeyAndDocumentInfos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfos;
													mDatabaseManager.documentInfoIterate(documentType, documentIDs,
															DMDocumentInfo::ProcInfo(
																	(DMDocumentInfo::ProcInfo::Proc)
																			addDocumentInfoToKeyAndDocumentInfoArray,
																	&keyAndDocumentInfos));

													return documentBackingsIterate(documentType, keyAndDocumentInfos,
															documentBackingKeyProc, userData);
												}
				OV<SError>					documentBackingsIterate(const CString& documentType, UInt32 sinceRevision,
													const OV<UInt32>& count, bool activeOnly,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Collect KeyAndDocumentInfos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfos;
													mDatabaseManager.documentInfoIterate(documentType, sinceRevision,
															count, activeOnly,
															DMDocumentInfo::ProcInfo(
																	(DMDocumentInfo::ProcInfo::Proc)
																			addDocumentInfoToKeyAndDocumentInfoArray,
																	&keyAndDocumentInfos));

													return documentBackingsIterate(documentType, keyAndDocumentInfos,
															documentBackingKeyProc, userData);
												}
				OV<SError>					documentBackingsIterate(const CString& documentType,
													const TArray<KeyAndDocumentInfo>& keyAndDocumentInfos,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Iterate infos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfosNotFound;
													TNArray<DMDocumentInfo>		documentInfosNotFound;
													for (TArray<KeyAndDocumentInfo>::Iterator iterator =
																	keyAndDocumentInfos.getIterator();
															iterator; iterator++) {
														// Check cache
														const	CString&							documentID =
																											iterator->
																													getDocumentInfo()
																													.getDocumentID();
														const	OR<I<CMDSSQLiteDocumentBacking> >	documentBacking =
																											mDocumentBackingByDocumentID[
																													documentID];
														if (documentBacking.hasReference()) {
															// Have in cache
															OV<SError>	error =
																				documentBackingKeyProc(
																						iterator->getKey(),
																						*documentBacking,
																						userData);
															ReturnErrorIfError(error);
														} else {
															// Don't have in cache
															keyAndDocumentInfosNotFound += *iterator;
															documentInfosNotFound += iterator->getDocumentInfo();
														}
													}

													// Collect DocumentContentInfos
													TNKeyConvertibleDictionary<SInt64, DMDocumentContentInfo>
															documentContentInfoByID;
													mDatabaseManager.documentContentInfoIterate(documentType,
															documentInfosNotFound,
															DMDocumentContentInfo::ProcInfo(
																	(DMDocumentContentInfo::ProcInfo::Proc)
																			addDocumentContentInfoToDictionary,
																	&documentContentInfoByID));

													// Iterate infos not found
													for (TArray<KeyAndDocumentInfo>::Iterator iterator =
																	keyAndDocumentInfosNotFound.getIterator();
															iterator; iterator++) {
														// Get DocumentContentInfo
														const	DMDocumentInfo&				documentInfo =
																									iterator->
																											getDocumentInfo();
																SInt64						id = documentInfo.getID();
														const	DMDocumentContentInfo		documentContentInfo =
																									*documentContentInfoByID[
																											id];

														// Load attachment info map
														CMDSDocument::AttachmentInfoByID	documentAttachmentInfoByID =
																									mDatabaseManager
																											.documentAttachmentInfoByID(
																													documentType,
																													id);

														// Create document backing
														I<CMDSSQLiteDocumentBacking>		documentBacking(
																									new CMDSSQLiteDocumentBacking(
																											id,
																											documentInfo
																													.getDocumentID(),
																											documentInfo
																													.getRevision(),
																											documentInfo
																													.isActive(),
																											documentContentInfo
																													.getCreationUniversalTime(),
																											documentContentInfo
																													.getModificationUniversalTime(),
																											documentContentInfo
																													.getPropertyMap(),
																											documentAttachmentInfoByID));
														mDocumentBackingByDocumentID.add(
																TSArray<I<CMDSSQLiteDocumentBacking> >(documentBacking));

														// Call proc
														OV<SError>	error =
																			documentBackingKeyProc(iterator->getKey(),
																					documentBacking, userData);
														ReturnErrorIfError(error);
													}

													return OV<SError>();
												}

				OV<I<MDSIndex> >			indexGet(const CString& name)
												{
													// Check if have loaded
													const	OR<I<MDSIndex> >	index = mIndexByName[name];
													if (index.hasReference())
														// Have loaded
														return OV<I<MDSIndex> >(*index);

													// Check if have stored
													OV<DMIndexInfo>	indexInfo = mDatabaseManager.indexInfo(name);
													if (indexInfo.hasValue()) {
														// Have stored
														I<MDSIndex>	index_(
																			new MDSIndex(name,
																					indexInfo->getDocumentType(),
																					indexInfo->getRelevantProperties(),
																					mDocumentStorage
																							.documentKeysPerformer(
																							indexInfo->
																									getKeysSelector()),
																					indexInfo->getKeysSelectorInfo(),
																					indexInfo->getLastRevision()));
														mIndexByName.set(name, index_);

														return OV<I<MDSIndex> >(index_);
													}

													return OV<I<MDSIndex> >();
												}
				void						indexIterate(const CString& name, const CString& documentType,
													const TArray<CString>& keys,
													CMDSSQLiteDocumentBacking::KeyProc documentBackingKeyProc,
													void* userData)
												{
													// Collect KeyAndDocumentInfos
													TNArray<KeyAndDocumentInfo>	keyAndDocumentInfos;
													mDatabaseManager.indexIterateDocumentInfos(name, documentType, keys,
															DMDocumentInfo::KeyProcInfo(
																	(DMDocumentInfo::KeyProcInfo::Proc)
																			addKeyAndDocumentInfoToArray,
																	&keyAndDocumentInfos));

													// Iterate document backings
													documentBackingsIterate(documentType, keyAndDocumentInfos,
															documentBackingKeyProc, userData);
												}
				void						indexUpdate(const I<MDSIndex>& index, const UpdatesInfo& updatesInfo)
												{
													// Update Index
													MDSIndex::UpdateResults	indexUpdateResults =
																					index->update(
																							updatesInfo
																									.getUpdateInfos());

													// Check if have updates
													if (indexUpdateResults.getKeysInfos().hasValue() ||
															!updatesInfo.getRemovedIDs().isEmpty())
														// Update database
														mDatabaseManager.indexUpdate(index->getName(),
																indexUpdateResults.getKeysInfos(),
																updatesInfo.getRemovedIDs(),
																indexUpdateResults.getLastRevision());
												}

				UpdatesInfo					getUpdatesInfo(const CString& documentType, UInt32 sinceRevision)
												{
													// Collect update infos
													UpdatesInfoBuilder	updatesInfoBuilder(mDocumentStorage,
																				mDocumentStorage.documentCreateInfo(
																						documentType),
																				mBatchByThreadRef[
																						CThread::
																								getCurrentRefAsString()]);
													documentBackingsIterate(documentType, sinceRevision, OV<UInt32>(),
															false,
															(CMDSSQLiteDocumentBacking::KeyProc)
																	processDocumentInfoForGetUpdatesInfo,
															&updatesInfoBuilder);

													return updatesInfoBuilder.getUpdatesInfo();
												}

				void						update(const CString& documentType, const UpdatesInfo& updatesInfo)
												{
													// Figure the minimum version in the updatesInfo
													OV<UInt32>	minimumRevision;
													for (TArray<MDSUpdateInfo>::Iterator iterator =
																	updatesInfo.getUpdateInfos().getIterator();
															iterator; iterator++)
														// Update minimum revision
														minimumRevision.setValue(
																minimumRevision.hasValue() ?
																		std::min<UInt32>(*minimumRevision,
																				iterator->getRevision()) :
																		iterator->getRevision());

													// Setup
													TNDictionary<UpdatesInfo>	bringUpToDateUpdatesInfoBySinceRevision;

													// Update caches
													const	OR<TNArray<I<MDSCache> > >	caches =
																								mCachesByDocumentType[
																										documentType];
													if (caches.hasReference())
														// Iterate caches
														for (TArray<I<MDSCache> >::Iterator iterator =
																		caches->getIterator();
																iterator; iterator++) {
															// Check revision state
															if (!minimumRevision.hasValue() ||
																	(((*iterator)->getLastRevision() + 1) ==
																			*minimumRevision))
																// Update cache
																cacheUpdate(*iterator, updatesInfo);
															else {
																// Bring up to date
																CString					key((*iterator)->getLastRevision());
																const	OR<UpdatesInfo>	existingBringUpToDateUpdatesInfo =
																								bringUpToDateUpdatesInfoBySinceRevision[
																										key];
																if (existingBringUpToDateUpdatesInfo.hasReference())
																	// Have info
																	cacheUpdate(*iterator,
																			*existingBringUpToDateUpdatesInfo);
																else {
																	// Retrieve info
																	UpdatesInfo	bringUpToDateUpdatesInfo =
																						getUpdatesInfo(documentType,
																								(*iterator)->
																										getLastRevision());
																	bringUpToDateUpdatesInfoBySinceRevision.set(key,
																			bringUpToDateUpdatesInfo);
																	cacheUpdate(*iterator, bringUpToDateUpdatesInfo);
																}
															}
														}

													// Update collections
													const	OR<TNArray<I<MDSCollection> > >	collections =
																									mCollectionsByDocumentType[
																											documentType];
													if (collections.hasReference())
														// Iterate collections
														for (TArray<I<MDSCollection> >::Iterator iterator =
																		collections->getIterator();
																iterator; iterator++) {
															// Check revision state
															if (!minimumRevision.hasValue() ||
																	(((*iterator)->getLastRevision() + 1) ==
																			*minimumRevision))
																// Update collection
																collectionUpdate(*iterator, updatesInfo);
															else {
																// Bring up to date
																CString					key((*iterator)->
																								getLastRevision());
																const	OR<UpdatesInfo>	existingBringUpToDateUpdatesInfo =
																								bringUpToDateUpdatesInfoBySinceRevision[
																										key];
																if (existingBringUpToDateUpdatesInfo.hasReference())
																	// Have info
																	collectionUpdate(*iterator,
																			*existingBringUpToDateUpdatesInfo);
																else {
																	// Retrieve info
																	UpdatesInfo	bringUpToDateUpdatesInfo =
																						getUpdatesInfo(documentType,
																								(*iterator)->
																										getLastRevision());
																	bringUpToDateUpdatesInfoBySinceRevision.set(key,
																			bringUpToDateUpdatesInfo);
																	collectionUpdate(*iterator,
																			bringUpToDateUpdatesInfo);
																}
															}
														}

													// Update indexes
													const	OR<TNArray<I<MDSIndex> > >	indexes =
																								mIndexesByDocumentType[
																										documentType];
													if (indexes.hasReference())
														// Iterate indexes
														for (TArray<I<MDSIndex> >::Iterator iterator =
																		indexes->getIterator();
																iterator; iterator++) {
															// Check revision state
															if (!minimumRevision.hasValue() ||
																	(((*iterator)->getLastRevision() + 1) ==
																			*minimumRevision))
																// Update index
																indexUpdate(*iterator, updatesInfo);
															else {
																// Bring up to date
																CString					key((*iterator)->getLastRevision());
																const	OR<UpdatesInfo>	existingBringUpToDateUpdatesInfo =
																								bringUpToDateUpdatesInfoBySinceRevision[
																										key];
																if (existingBringUpToDateUpdatesInfo.hasReference())
																	// Have info
																	indexUpdate(*iterator,
																			*existingBringUpToDateUpdatesInfo);
																else {
																	// Retrieve info
																	UpdatesInfo	bringUpToDateUpdatesInfo =
																						getUpdatesInfo(documentType,
																								(*iterator)->
																										getLastRevision());
																	bringUpToDateUpdatesInfoBySinceRevision.set(key,
																			bringUpToDateUpdatesInfo);
																	indexUpdate(*iterator, bringUpToDateUpdatesInfo);
																}
															}
														}
												}

				void						process(const CString& documentID,
													const MDSBatchDocumentInfo& batchDocumentInfo,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													const TSet<CString>& updatedProperties,
													const TSet<CString>& removedProperties,
													const CMDSDocument::Info& documentInfo,
													MDSUpdateInfoBatchQueue& updateInfoBatchQueue,
													TNArray<I<CMDSDocument> >& createdDocuments,
													CMDSDocument::UpdatedNotificationInfos& updatedNotificationInfos,
													CMDSDocument::AttachmentNotificationInfos&
															attachmentCreatedNotificationInfos,
													CMDSDocument::AttachmentNotificationInfos&
															attachmentUpdatedNotificationInfos,
													CMDSDocument::AttachmentRemovedNotificationInfos&
															attachmentRemovedNotificationInfos,
													bool isCreate)
												{
													// Create document
													I<CMDSDocument>	document =
																			documentInfo.create(documentID,
																					mDocumentStorage);

													// Add updates to BatchQueue
													updateInfoBatchQueue.add(
															isCreate ?
																	MDSUpdateInfo(document,
																			documentBacking->getRevision(),
																			documentBacking->getID()) :
																	MDSUpdateInfo(document,
																			documentBacking->getRevision(),
																			documentBacking->getID(),
																			TNSet<CString>(updatedProperties)
																					.insertFrom(removedProperties)));

													// Process attachments
													for (TSet<CString>::Iterator iterator =
																	batchDocumentInfo
																			.getRemovedAttachmentIDs()
																			.getIterator();
															iterator; iterator++) {
														// Remove attachment
														documentBacking->attachmentRemove(
																batchDocumentInfo.getDocumentType(), *iterator,
																mDatabaseManager);

														// Add notification info
														attachmentRemovedNotificationInfos +=
																CMDSDocument::AttachmentRemovedNotificationInfo(
																		document, *iterator);
													}

													const	TDictionary<MDSBatch::AddAttachmentInfo>&
																addAttachmentInfosByID =
																		batchDocumentInfo
																				.getAddAttachmentInfosByID();
													for (TDictionary<MDSBatch::AddAttachmentInfo>::ValueIterator
																	iterator =
																			addAttachmentInfosByID.getValueIterator();
															iterator; iterator++) {
														// Add attachment
														CMDSDocument::AttachmentInfo	attachmentInfo =
																								documentBacking->attachmentAdd(
																										batchDocumentInfo
																												.getDocumentType(),
																										iterator->
																												getInfo(),
																										iterator->
																												getContent(),
																										mDatabaseManager);

														// Add notification info
														attachmentCreatedNotificationInfos +=
																CMDSDocument::AttachmentNotificationInfo(document,
																		attachmentInfo);
													}

													const	TDictionary<MDSBatch::UpdateAttachmentInfo>&
																	updateAttachmentInfosByID =
																			batchDocumentInfo
																					.getUpdateAttachmentInfosByID();
													for (TDictionary<MDSBatch::UpdateAttachmentInfo>::ValueIterator
																	iterator =
																			updateAttachmentInfosByID
																					.getValueIterator();
															iterator; iterator++) {
														// Update attachment
														documentBacking->attachmentUpdate(
																batchDocumentInfo.getDocumentType(), iterator->getID(),
																iterator->getInfo(), iterator->getContent(),
																mDatabaseManager);

														// Note the attachment as it now stands - retrieve the map into a local
														//	as it is returned by value
																CMDSDocument::AttachmentInfoByID	attachmentInfoByID =
																											documentBacking->
																													getDocumentAttachmentInfoByID();
														const	OR<CMDSDocument::AttachmentInfo>	attachmentInfo =
																											attachmentInfoByID[
																													iterator->getID()];
														if (attachmentInfo.hasReference())
															// Have attachment info
															attachmentUpdatedNotificationInfos +=
																	CMDSDocument::AttachmentNotificationInfo(document, *attachmentInfo);
													}

													// Note document notification
													if (isCreate)
														// Created
														createdDocuments += document;
													else if (!updatedProperties.isEmpty() ||
															!removedProperties.isEmpty())
														// Updated
														updatedNotificationInfos +=
																CMDSDocument::UpdatedNotificationInfo(document,
																		updatedProperties, removedProperties);
												}

		static	void						addDocumentInfoToDocumentFullInfoArray(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													TNArray<CMDSDocument::FullInfo>* documentFullInfos)
												{ (*documentFullInfos) += documentBacking->getDocumentFullInfo(); }
		static	void						addDocumentIDToDocumentIDDictionary(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													TDictionary<CString>* documentIDByKey)
												{ documentIDByKey->set(key, documentBacking->getDocumentID()); }
		static	void						addDocumentInfoToDocumentFullInfoDictionary(const CString& key,
														const I<CMDSSQLiteDocumentBacking>& documentBacking,
												TNDictionary<CMDSDocument::FullInfo>* documentFullInfoByKey)
												{ documentFullInfoByKey->set(key,
														documentBacking->getDocumentFullInfo()); }
		static	OV<SError>					addDocumentInfoToDocumentRevisionInfoArray(
													const DMDocumentInfo& documentInfo,
													TNArray<CMDSDocument::RevisionInfo>* documentRevisionInfos)
												{
													// Add
													(*documentRevisionInfos) += documentInfo.getDocumentRevisionInfo();

													return OV<SError>();
												}
		static	OV<SError>					addDocumentInfoToDocumentRevisionInfoDictionary(const CString& key,
													const DMDocumentInfo& documentInfo,
													TNDictionary<CMDSDocument::RevisionInfo>* documentRevisionInfoByKey)
												{
													// Add
													documentRevisionInfoByKey->set(key,
															CMDSDocument::RevisionInfo(documentInfo.getDocumentID(),
																	documentInfo.getRevision()));

													return OV<SError>();
												}
		static	OV<SError>					addDocumentInfoToKeyAndDocumentInfoArray(const DMDocumentInfo& documentInfo,
													TNArray<KeyAndDocumentInfo>* keyAndDocumentInfos)
												{
													// Add
													(*keyAndDocumentInfos) +=
															KeyAndDocumentInfo(CString::mEmpty, documentInfo);

													return OV<SError>();
												}
		static	OV<SError>					addKeyAndDocumentInfoToArray(const CString& key,
													const DMDocumentInfo& documentInfo,
													TNArray<KeyAndDocumentInfo>* keyAndDocumentInfos)
												{
													// Add
													(*keyAndDocumentInfos) += KeyAndDocumentInfo(key, documentInfo);

													return OV<SError>();
												}
		static	OV<SError>					addDocumentContentInfoToDictionary(
													const DMDocumentContentInfo& documentContentInfo,
													TNKeyConvertibleDictionary<SInt64, DMDocumentContentInfo>*
															documentContentInfoByID)
												{
													// Add
													documentContentInfoByID->set(documentContentInfo.getID(),
															documentContentInfo);

													return OV<SError>();
												}
		static	void						addDocumentIDToArray(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													TNArray<CString>* documentIDs)
												{ documentIDs->add(documentBacking->getDocumentID()); }

		static	void						batch(BatchInfo* batchInfo)
												{
													// Setup
															Internals&					internals =
																								batchInfo->
																										getInternals();
															CMDSDocumentStorage&		documentStorage =
																								internals
																										.mDocumentStorage;
															CMDSSQLiteDatabaseManager&	databaseManager =
																								internals
																										.mDatabaseManager;
													const	MDSBatch&					batch = batchInfo->getBatch();

													// Iterate all document changes
													MDSBatchDocumentInfoByDocumentIDByDocumentType	batchDocumentInfoByDocumentType =
																											batch.documentGetInfosByDocumentType();
													for (MDSBatchDocumentInfoByDocumentIDByDocumentType::Iterator
																	documentTypeIterator =
																			batchDocumentInfoByDocumentType
																					.getIterator();
															documentTypeIterator; documentTypeIterator++) {
														// Setup
														const	CString&				documentType =
																								documentTypeIterator
																										.getKey();
														const	CMDSDocument::Info&		documentInfo =
																								documentStorage
																										.documentCreateInfo(
																												documentType);
																Info					info(internals, documentType);
																MDSUpdateInfoBatchQueue	updateInfoBatchQueue(
																								databaseManager
																										.getVariableNumberLimit(),
																								(MDSUpdateInfoBatchQueue::Proc)
																										processUpdates,
																								&info);
																MDSRemoveBatchQueue		removeBatchQueue(
																								databaseManager
																										.getVariableNumberLimit(),
																								(MDSRemoveBatchQueue::Proc)
																										processRemoves,
																								&info);
														for (MDSBatchDocumentInfoByDocumentID::Iterator
																		documentIDIterator =
																				documentTypeIterator
																						.getValue()
																						.getIterator();
																documentIDIterator; documentIDIterator++) {
															// Setup
															const	CString&				documentID =
																									documentIDIterator
																											.getKey();
															const	MDSBatchDocumentInfo&	batchDocumentInfo =
																									documentIDIterator
																											.getValue();

															// Check removed
															const	OR<I<CMDSSQLiteDocumentBacking> >&	documentBacking =
																												batchDocumentInfo
																														.getDocumentBacking();
															if (!batchDocumentInfo.isRemoved()) {
																// Add/update document
																if (documentBacking.hasReference()) {
																	// Update document
																	(*documentBacking)->update(documentType,
																			batchDocumentInfo.getUpdatedPropertyMap(),
																			batchDocumentInfo.getRemovedProperties(),
																			databaseManager);

																	// Process
																	internals.process(documentID, batchDocumentInfo,
																			*documentBacking,
																			TNSet<CString>(
																					batchDocumentInfo.getUpdatedPropertyMap()
																							.getKeys()),
																			batchDocumentInfo.getRemovedProperties(),
																			documentInfo,
																			updateInfoBatchQueue,
																			batchInfo->getCreatedDocuments(),
																			batchInfo->getUpdatedNotificationInfos(),
																			batchInfo->
																					getAttachmentCreatedNotificationInfos(),
																			batchInfo->
																					getAttachmentUpdatedNotificationInfos(),
																			batchInfo->
																					getAttachmentRemovedNotificationInfos(),
																			false);
																} else {
																	// Add document
																	I<CMDSSQLiteDocumentBacking>	newDocumentBacking(
																											new CMDSSQLiteDocumentBacking(
																													documentType,
																													documentID,
																													batchDocumentInfo
																															.getCreationUniversalTime(),
																													batchDocumentInfo
																															.getModificationUniversalTime(),
																													batchDocumentInfo
																															.getUpdatedPropertyMap(),
																													databaseManager));
																	internals.mDocumentBackingByDocumentID.add(
																			TSArray<I<CMDSSQLiteDocumentBacking> >(
																					newDocumentBacking));

																	// Process
																	internals.process(documentID, batchDocumentInfo,
																			newDocumentBacking,
																			TNSet<CString>(
																					batchDocumentInfo.getUpdatedPropertyMap()
																							.getKeys()),
																			TNSet<CString>(), documentInfo,
																			updateInfoBatchQueue,
																			batchInfo->getCreatedDocuments(),
																			batchInfo->getUpdatedNotificationInfos(),
																			batchInfo->
																					getAttachmentCreatedNotificationInfos(),
																			batchInfo->
																					getAttachmentUpdatedNotificationInfos(),
																			batchInfo->
																					getAttachmentRemovedNotificationInfos(),
																			true);
																}
															} else if (documentBacking.hasReference()) {
																// Call document removed procs - before any removal
																//	work so the document is still readable
																DocumentRemovedCallbacks	documentRemovedCallbacks =
																								documentStorage
																										.documentRemovedCallbacks(
																												documentType);
																if (!documentRemovedCallbacks.isEmpty()) {
																	// Create document
																	I<CMDSDocument>	document =
																							documentInfo.create(
																									documentID,
																									documentStorage);

																	// Call document removed procs
																	for (TArray<CMDSDocument::RemovedCallback>::Iterator
																					iterator =
																							documentRemovedCallbacks
																									.getIterator();
																			iterator; iterator++)
																		// Call proc
																		iterator->notify(document);
																}

																// Remove document
																databaseManager.documentRemove(documentType,
																		(*documentBacking)->getID());
																internals.mDocumentBackingByDocumentID.remove(
																		TSArray<CString>(
																				(*documentBacking)->getDocumentID()));

																// Add updates to BatchQueue
																removeBatchQueue.add((*documentBacking)->getID());
															}
														}

														// Finalize updates
														removeBatchQueue.finalize();
														updateInfoBatchQueue.finalize();
													}

													// Iterate all association changes
													TSet<CString>	associationNames =
																			batch.associationGetUpdatedNames();
													for (TSet<CString>::Iterator associationNameIterator =
																	associationNames.getIterator();
															associationNameIterator; associationNameIterator++) {
														// Update association
														DMAssociationInfo	associationInfo =
																					*databaseManager
																							.associationInfo(
																									*associationNameIterator);
														databaseManager.associationUpdate(*associationNameIterator,
																batch.associationGetUpdates(*associationNameIterator),
																associationInfo.getFromDocumentType(),
																associationInfo.getToDocumentType());
													}
												}

		static	void						documentUpdate(DocumentUpdateInfo* documentUpdateInfo)
												{
													// Setup
													Internals&						internals =
																							documentUpdateInfo->
																									getInternals();
													CMDSSQLiteDatabaseManager&		databaseManager =
																							internals.mDatabaseManager;
													MDSDocumentUpdateByDocumentID	documentUpdateInfoByDocumentID;
													TNArray<CString>				documentIDs;
													for (TArray<CMDSDocument::UpdateInfo>::Iterator iterator =
																	documentUpdateInfo->getDocumentUpdateInfos()
																			.getIterator();
															iterator; iterator++) {
														// Update
														documentUpdateInfoByDocumentID.set(iterator->getDocumentID(),
																*iterator);
														documentIDs += iterator->getDocumentID();
													}

													Info						info(internals,
																						documentUpdateInfo->
																								getDocumentType());
													MDSUpdateInfoBatchQueue		updateInfoBatchQueue(
																						databaseManager
																								.getVariableNumberLimit(),
																						(MDSUpdateInfoBatchQueue::Proc)
																								processUpdates,
																						&info);
													MDSRemoveBatchQueue			removeBatchQueue(
																						databaseManager
																								.getVariableNumberLimit(),
																						(MDSRemoveBatchQueue::Proc)
																								processRemoves,
																						&info);
													ProcessDocumentUpdateInfo	processDocumentUpdateInfo(internals,
																						documentUpdateInfo->
																								getDocumentType(),
																						documentUpdateInfo->
																								getDocumentFullInfos(),
																						documentUpdateInfoByDocumentID,
																						updateInfoBatchQueue,
																						removeBatchQueue,
																						documentUpdateInfo->
																								getUpdatedNotificationInfos());

													// Iterate document IDs
													internals.documentBackingsIterate(
															documentUpdateInfo->getDocumentType(), documentIDs,
															(CMDSSQLiteDocumentBacking::KeyProc)
																	processDocumentInfoForDocumentUpdate,
															&processDocumentUpdateInfo);

													// Finalize updates
													removeBatchQueue.finalize();
													updateInfoBatchQueue.finalize();
												}

		static	OV<SError>					processDocumentBackingForDocumentIDs(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													DocumentBackingDocumentIDsIterateInfo*
															documentBackingDocumentIDsIterateInfo)
												{ return documentBackingDocumentIDsIterateInfo->processX(
														documentBacking); }
		static	OV<SError>					processDocumentBackingForSinceRevision(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													DocumentBackingSinceRevisionIterateInfo*
															documentBackingSinceRevisionIterateInfo)
												{ return documentBackingSinceRevisionIterateInfo->processX(
														documentBacking->getDocumentID()); }
		static	void						processDocumentCreate(DocumentCreateInfo* documentCreateInfo)
												{
													// Setup
													Internals&				internals =
																					documentCreateInfo->getInternals();
													UniversalTime			universalTime =
																					SUniversalTime::getCurrent();
													Info					info(internals,
																					documentCreateInfo->
																							getDocumentInfoForNew()
																							.getDocumentType());
													MDSUpdateInfoBatchQueue	batchQueue(
																					internals.mDatabaseManager
																							.getVariableNumberLimit(),
																					(MDSUpdateInfoBatchQueue::Proc)
																							processUpdates,
																					&info);

													// Iterate document create infos
													for (TArray<CMDSDocument::CreateInfo>::Iterator iterator =
																	documentCreateInfo->getDocumentCreateInfos()
																			.getIterator();
															iterator; iterator++) {
														// Setup
														CString	documentID =
																		iterator->getDocumentID().hasValue() ?
																				*iterator->getDocumentID() :
																				CUUID().getBase64String();

														// Will be creating document
														internals.mDocumentsBeingCreatedPropertyMapByDocumentID.set(
																documentID, iterator->getPropertyMap());

														// Create
														I<CMDSDocument>	document =
																				documentCreateInfo->
																								getDocumentInfoForNew()
																						.create(documentID,
																								internals
																										.mDocumentStorage);

														// Remove property map
														CDictionary	propertyMap =
																			*internals
																					.mDocumentsBeingCreatedPropertyMapByDocumentID
																					.get(documentID);
														internals.mDocumentsBeingCreatedPropertyMapByDocumentID.remove(
																documentID);

														// Add document
														UniversalTime					creationUniversalTime =
																								iterator->
																										getCreationUniversalTime()
																										.getValue(universalTime);
														UniversalTime					modificationUniversalTime =
																								iterator->
																										getModificationUniversalTime()
																										.getValue(universalTime);
														I<CMDSSQLiteDocumentBacking>	documentBacking(
																								new CMDSSQLiteDocumentBacking(
																										documentCreateInfo->
																												getDocumentInfoForNew()
																												.getDocumentType(),
																										documentID,
																										creationUniversalTime,
																										modificationUniversalTime,
																										iterator->
																												getPropertyMap(),
																										internals
																												.mDatabaseManager));
														internals.mDocumentBackingByDocumentID.add(
																TSArray<I<CMDSSQLiteDocumentBacking> >(documentBacking));
														documentCreateInfo->add(
																CMDSDocument::CreateResultInfo(
																		documentCreateInfo->getDocumentInfoForNew()
																				.create(
																						documentID,
																						internals.mDocumentStorage),
																						CMDSDocument::OverviewInfo(
																								documentID,
																								documentBacking->
																										getRevision(),
																								creationUniversalTime,
																								modificationUniversalTime)));

														// Add update info
														batchQueue.add(
																MDSUpdateInfo(document, documentBacking->getRevision(),
																		documentBacking->getID()));
													}

													// Finalize batch queue
													batchQueue.finalize();
												}
		static	void						processDocumentInfoForDocumentUpdate(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													ProcessDocumentUpdateInfo* processDocumentUpdateInfo)
												{
													// Setup
															Internals&					internals =
																								processDocumentUpdateInfo->
																										getInternals();
													const	CMDSDocument::UpdateInfo&	documentUpdateInfo =
																								processDocumentUpdateInfo->
																										getDocumentUpdateInfo(
																												documentBacking->
																														getDocumentID());

													// Check active
													if (documentUpdateInfo.getActive()) {
														// Update document backing
														documentBacking->update(
																processDocumentUpdateInfo->getDocumentType(),
																documentUpdateInfo.getUpdated(),
																documentUpdateInfo.getRemoved(),
																internals.mDatabaseManager);

														// Setup
														I<CMDSDocument>	document =
																				processDocumentUpdateInfo->
																						documentCreate(
																								documentBacking->
																										getDocumentID());
														TNSet<CString>	updatedProperties(
																				documentUpdateInfo.getUpdated()
																						.getKeys());
														TNSet<CString>	removedProperties(
																				documentUpdateInfo.getRemoved());

														// Add update
														processDocumentUpdateInfo->update(document,
																documentBacking->getRevision(),
																documentBacking->getID(),
																TNSet<CString>(updatedProperties)
																		.insertFrom(removedProperties));

														// Note document updated - deferred until storage has settled
														if (!updatedProperties.isEmpty() ||
																!removedProperties.isEmpty())
															// Have property changes
															processDocumentUpdateInfo->getUpdatedNotificationInfos() +=
																	CMDSDocument::UpdatedNotificationInfo(document,
																			updatedProperties, removedProperties);
													} else {
														// Call document removed procs - before any removal work so
														//	the document is still readable
														processDocumentUpdateInfo->notifyRemoved(
																documentBacking->getDocumentID());

														// Remove document
														internals.mDatabaseManager.documentRemove(
																processDocumentUpdateInfo->getDocumentType(),
																documentBacking->getID());
														internals.mDocumentBackingByDocumentID.remove(
																TSArray<CString>(documentBacking->getDocumentID()));

														// Add remove
														processDocumentUpdateInfo->remove(documentBacking->getID());
													}

													// Add document full info
													processDocumentUpdateInfo->add(
															documentBacking->getDocumentFullInfo());
												}
		static	void						processDocumentInfoForGetUpdatesInfo(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													UpdatesInfoBuilder* updatesInfoBuilder)
												{
													// Query batch info
													bool	removed = false;
													if (updatesInfoBuilder->getBatch().hasReference()) {
														// Have batch
														OR<MDSBatchDocumentInfo>	batchDocumentInfo =
																							(*updatesInfoBuilder->getBatch())->
																											documentInfoGet(
																									documentBacking->
																											getDocumentID());
														if (batchDocumentInfo.hasReference())
															// Have document info
															removed = batchDocumentInfo->isRemoved();
													}

													// Check if processing this document
													if (!removed && documentBacking->getActive())
														// Append info
														updatesInfoBuilder->addUpdateInfo(documentBacking);
													else
														// Removed
														updatesInfoBuilder->noteRemoved(documentBacking);
												}
		static	void						processRemoves(const DMIDArray& removedIDs, Info* info)
												{ info->getInternals().update(info->getDocumentType(),
														UpdatesInfo(removedIDs)); }
		static	void						processUpdates(const TArray<MDSUpdateInfo>& updateInfos, Info* info)
												{ info->getInternals().update(info->getDocumentType(),
														UpdatesInfo(updateInfos)); }
		static	OV<SError>					removeDocumentIDFromSet(const DMDocumentInfo& documentInfo,
													TNSet<CString>* documentIDs)
												{
													// Remove
													documentIDs->remove(documentInfo.getDocumentID());

													return OV<SError>();
												}
		static	void						storeDocumentBacking(const CString& key,
													const I<CMDSSQLiteDocumentBacking>& documentBacking,
													OV<I<CMDSSQLiteDocumentBacking> >* documentBackingValue)
												{ documentBackingValue->setValue(documentBacking); }

	public:
		CMDSDocumentStorage&									mDocumentStorage;

		TNLockingDictionary<I<CMDSAssociation> >				mAssociationByName;

		TNLockingDictionary<I<MDSBatch> >						mBatchByThreadRef;

		TNLockingDictionary<I<MDSCache> >						mCacheByName;
		TNLockingArrayDictionary<I<MDSCache> >					mCachesByDocumentType;

		TNLockingDictionary<I<MDSCollection> >					mCollectionByName;
		TNLockingArrayDictionary<I<MDSCollection> >				mCollectionsByDocumentType;

		CMDSSQLiteDatabaseManager								mDatabaseManager;

		TMDSDocumentBackingCache<I<CMDSSQLiteDocumentBacking> >	mDocumentBackingByDocumentID;
		TNLockingDictionary<CDictionary>						mDocumentsBeingCreatedPropertyMapByDocumentID;

		TNLockingDictionary<I<MDSIndex> >						mIndexByName;
		TNLockingArrayDictionary<I<MDSIndex> >					mIndexesByDocumentType;
};

//----------------------------------------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------------------------------
// MARK: - CMDSSQLite

// MARK: Lifecycle methods

//----------------------------------------------------------------------------------------------------------------------
CMDSSQLite::CMDSSQLite(const CFolder& folder, const CString& name)
//----------------------------------------------------------------------------------------------------------------------
{
	mInternals = new Internals(*this, folder, name);
}

//----------------------------------------------------------------------------------------------------------------------
CMDSSQLite::~CMDSSQLite()
//----------------------------------------------------------------------------------------------------------------------
{
	Delete(mInternals);
}

// MARK: CMDSDocumentStorage methods

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::associationRegister(const CString& name, const CString& fromDocumentType,
		const CString& toDocumentType)
//----------------------------------------------------------------------------------------------------------------------
{
	// Register
	mInternals->mDatabaseManager.associationRegister(name, fromDocumentType, toDocumentType);

	// Create or re-create association
	I<CMDSAssociation>	association(new CMDSAssociation(name, fromDocumentType, toDocumentType));

	// Add to map
	mInternals->mAssociationByName.set(name, association);

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSAssociation::Item> > CMDSSQLite::associationGet(const CString& name) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return TVResult<TArray<CMDSAssociation::Item> >(getUnknownAssociationError(name));

	// Get association items
	TArray<CMDSAssociation::Item>	associationItems =
											mInternals->mDatabaseManager.associationGet(name,
													(*association)->getFromDocumentType(),
													(*association)->getToDocumentType());

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference())
		// Apply batch changes
		associationItems = (*batch)->associationItemsApplyingChanges(name, associationItems);

	return TVResult<TArray<CMDSAssociation::Item> >(associationItems);
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::associationIterateFrom(const CString& name, const CString& fromDocumentID,
		const CString& toDocumentType, CMDSDocument::Proc proc, void* procUserData) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return OV<SError>(getUnknownAssociationError(name));

	// Get association items
	TVResult<TArray<CMDSAssociation::Item> >	associationItemsResult =
														mInternals->mDatabaseManager.associationGetFrom(name,
																fromDocumentID, (*association)->getFromDocumentType(),
																toDocumentType);
	ReturnErrorIfResultError(associationItemsResult);
	TArray<CMDSAssociation::Item>	associationItems = *associationItemsResult;

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference())
		// Apply batch changes
		associationItems = (*batch)->associationItemsApplyingChanges(name, associationItems);

	// Iterate document IDs;
	const	CMDSDocument::Info&	documentInfo = documentCreateInfo(toDocumentType);
	for (TArray<CMDSAssociation::Item>::Iterator iterator = associationItems.getIterator(); iterator; iterator++) {
		// Check fromDocumentID
		if (iterator->getFromDocumentID() == fromDocumentID) {
			// Call proc
			OV<SError>	error =
								proc(documentInfo.create(iterator->getToDocumentID(), (CMDSDocumentStorage&) *this),
										procUserData);
			ReturnErrorIfError(error);
		}
	}

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::associationIterateTo(const CString& name, const CString& fromDocumentType,
		const CString& toDocumentID, CMDSDocument::Proc proc, void* procUserData) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return OV<SError>(getUnknownAssociationError(name));

	// Get association items
	TVResult<TArray<CMDSAssociation::Item> >	associationItemsResult =
														mInternals->mDatabaseManager.associationGetTo(name,
																fromDocumentType, toDocumentID,
																(*association)->getToDocumentType());
	ReturnErrorIfResultError(associationItemsResult);
	TArray<CMDSAssociation::Item>	associationItems = *associationItemsResult;

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference())
		// Apply batch changes
		associationItems = (*batch)->associationItemsApplyingChanges(name, associationItems);

	// Iterate document IDs;
	const	CMDSDocument::Info&	documentInfo = documentCreateInfo(fromDocumentType);
	for (TArray<CMDSAssociation::Item>::Iterator iterator = associationItems.getIterator(); iterator; iterator++) {
		// Check fromDocumentID
		if (iterator->getToDocumentID() == toDocumentID) {
			// Call proc
			OV<SError>	error =
								proc(documentInfo.create(iterator->getFromDocumentID(), (CMDSDocumentStorage&) *this),
										procUserData);
			ReturnErrorIfError(error);
		}
	}

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<SValue> CMDSSQLite::associationGetValues(const CString& name, CMDSAssociation::GetValueAction action,
		const TArray<CString>& fromDocumentIDs, const CString& cacheName, const TArray<CString>& cachedValueNames) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return TVResult<SValue>(getUnknownAssociationError(name));
	OV<I<MDSCache> >	cache = mInternals->cacheGet(cacheName);
	if (!cache.hasValue())
		return TVResult<SValue>(getUnknownCacheError(cacheName));
	for (TArray<CString>::Iterator iterator = cachedValueNames.getIterator(); iterator; iterator++) {
		// Check if have info for this cachedValueName
		if (!(*cache)->hasValueInfo(*iterator))
			return TVResult<SValue>(getUnknownCacheValueName(*iterator));
	}

	// Setup
	TNArray<CString>	fromDocumentIDsUse(fromDocumentIDs);

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// Get updates
		TArray<CMDSAssociation::Update>	associationUpdates = (*batch)->associationGetUpdates(name);
		for (TArray<CMDSAssociation::Update>::Iterator iterator = associationUpdates.getIterator(); iterator;
				iterator++) {
			// Check action
			if (iterator->getAction() == CMDSAssociation::Update::kActionAdd)
				// Add
				fromDocumentIDsUse += iterator->getItem().getFromDocumentID();
			else
				// Remove
				fromDocumentIDsUse -= iterator->getItem().getFromDocumentID();
		}
	}

	// Check action
	switch (action) {
		case CMDSAssociation::kGetValueActionDetail:
			// Detail
			return mInternals->mDatabaseManager.associationDetail(*association, fromDocumentIDsUse, *cache,
					cachedValueNames);

		case CMDSAssociation::kGetValueActionSum:
			// Sum
			return mInternals->mDatabaseManager.associationSum(*association, fromDocumentIDsUse, *cache,
					cachedValueNames);

#if defined(TARGET_OS_WINDOWS)
		default:
			return TVResult<SValue>(SError::mUnimplemented);
#endif
	}
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::associationUpdate(const CString& name, const TArray<CMDSAssociation::Update>& updates)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return OV<SError>(getUnknownAssociationError(name));

	// Check if have updates
	if (updates.isEmpty())
		return OV<SError>();

	// Setup
	TNSet<CString>	updateFromDocumentIDs = CMDSAssociation::Update::getFromDocumentIDsSet(updates);
	mInternals->mDatabaseManager.documentInfoIterate((*association)->getFromDocumentType(),
			updateFromDocumentIDs.getArray(),
			DMDocumentInfo::ProcInfo((DMDocumentInfo::ProcInfo::Proc) Internals::removeDocumentIDFromSet,
					&updateFromDocumentIDs));

	TNSet<CString>	updateToDocumentIDs = CMDSAssociation::Update::getToDocumentIDsSet(updates);
	mInternals->mDatabaseManager.documentInfoIterate((*association)->getToDocumentType(),
			updateToDocumentIDs.getArray(),
			DMDocumentInfo::ProcInfo((DMDocumentInfo::ProcInfo::Proc) Internals::removeDocumentIDFromSet,
					&updateToDocumentIDs));

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		// Ensure all update from documentIDs exist
		updateFromDocumentIDs -= (*batch)->documentIDsGet((*association)->getFromDocumentType());
		if (!updateFromDocumentIDs.isEmpty())
			return OV<SError>(getUnknownDocumentIDError(updateFromDocumentIDs.getArray()[0]));

		// Ensure all update to documentIDs exist
		updateToDocumentIDs -= (*batch)->documentIDsGet((*association)->getToDocumentType());
		if (!updateToDocumentIDs.isEmpty())
			return OV<SError>(getUnknownDocumentIDError(updateToDocumentIDs.getArray()[0]));

		// Update
		(*batch)->associationNoteUpdated(name, updates);
	} else {
		// Not in batch
		if (!updateFromDocumentIDs.isEmpty())
			return OV<SError>(getUnknownDocumentIDError(updateFromDocumentIDs.getArray()[0]));
		if (!updateToDocumentIDs.isEmpty())
			return OV<SError>(getUnknownDocumentIDError(updateToDocumentIDs.getArray()[0]));

		// Update
		mInternals->mDatabaseManager.associationUpdate(name, updates, (*association)->getFromDocumentType(),
				(*association)->getToDocumentType());
	}

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::cacheRegister(const CString& name, const CString& documentType,
		const OV<TArray<CString> >& relevantProperties, const TArray<CacheValueInfo>& cacheValueInfos)
//----------------------------------------------------------------------------------------------------------------------
{
	// Remove current cache if found
	if (mInternals->mCacheByName.contains(name))
		// Remove
		mInternals->mCacheByName.remove(name);

	// Setup
	TNArray<DMCacheValueInfo>	_cacheValueInfos;
	TNArray<SMDSCacheValueInfo>	__cacheValueInfos;
	for (TArray<CacheValueInfo>::Iterator iterator = cacheValueInfos.getIterator(); iterator; iterator++) {
		// Add
		_cacheValueInfos +=
				DMCacheValueInfo(iterator->getValueInfo().getName(), iterator->getValueInfo().getValueType(),
						iterator->getSelector());
		__cacheValueInfos +=
				SMDSCacheValueInfo(iterator->getValueInfo(), documentValueInfo(iterator->getSelector()));
	}

	// Register cache
	UInt32	lastRevision =
					mInternals->mDatabaseManager.cacheRegister(name, documentType, relevantProperties,
							_cacheValueInfos);

	// Create or re-create
	I<MDSCache>	cache(new MDSCache(name, documentType, relevantProperties, __cacheValueInfos, lastRevision));

	// Add to maps
	mInternals->mCacheByName.set(name, cache);
	mInternals->mCachesByDocumentType.add(documentType, cache);

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CDictionary> > CMDSSQLite::cacheGetValues(const CString& name, const TArray<CString>& valueNames,
		const OV<TArray<CString> >& documentIDs)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OR<I<MDSCache> >	cache = mInternals->mCacheByName.get(name);
	if (!cache.hasReference())
		return TVResult<TArray<CDictionary> >(getUnknownCacheError(name));

	if (valueNames.isEmpty())
		return TVResult<TArray<CDictionary> >(getMissingValueNamesError());

	for (TArray<CString>::Iterator iterator = valueNames.getIterator(); iterator; iterator++) {
		// Ensure we have this value name
		if (!(*cache)->hasValueInfo(*iterator))
			return TVResult<TArray<CDictionary> >(getUnknownCacheValueName(*iterator));
	}

	// Bring up to date
	mInternals->cacheUpdate(*cache, mInternals->getUpdatesInfo((*cache)->getDocumentType(),
			(*cache)->getLastRevision()));

	return mInternals->mDatabaseManager.cacheGetValues(*cache, valueNames, documentIDs);
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::collectionRegister(const CString& name, const CString& documentType,
		const OV<TArray<CString> >& relevantProperties, bool isUpToDate, const CDictionary& isIncludedInfo,
		const CMDSDocument::IsIncludedPerformer& documentIsIncludedPerformer)
//----------------------------------------------------------------------------------------------------------------------
{
	// Remove current collection if found
	if (mInternals->mCollectionByName.contains(name))
		// Remove
		mInternals->mCollectionByName.remove(name);

	// Register collection
	UInt32	lastRevision =
					mInternals->mDatabaseManager.collectionRegister(name, documentType, relevantProperties,
							documentIsIncludedPerformer.getSelector(), isIncludedInfo, isUpToDate);

	// Create or re-create collection
	I<MDSCollection>	collection(
								new MDSCollection(name, documentType, relevantProperties, documentIsIncludedPerformer,
										isIncludedInfo, lastRevision));

	// Add to maps
	mInternals->mCollectionByName.set(name, collection);
	mInternals->mCollectionsByDocumentType.add(documentType, collection);

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<UInt32> CMDSSQLite::collectionGetDocumentCount(const CString& name) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSCollection> >	collection = mInternals->collectionGet(name);
	if (!collection.hasValue())
		return TVResult<UInt32>(getUnknownCollectionError(name));
	if (mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()].hasReference())
		return TVResult<UInt32>(getIllegalInBatchError());

	// Bring up to date
	mInternals->collectionUpdate(*collection, mInternals->getUpdatesInfo((*collection)->getDocumentType(),
			(*collection)->getLastRevision()));

	return TVResult<UInt32>(mInternals->mDatabaseManager.collectionGetDocumentCount(name));
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::collectionIterate(const CString& name, const CString& documentType, CMDSDocument::Proc proc,
		void* procUserData) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSCollection> >	collection = mInternals->collectionGet(name);
	if (!collection.hasValue())
		return OV<SError>(getUnknownCollectionError(name));
	if (mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()].hasReference())
		return OV<SError>(getIllegalInBatchError());

	// Bring up to date
	mInternals->collectionUpdate(*collection, mInternals->getUpdatesInfo((*collection)->getDocumentType(),
			(*collection)->getLastRevision()));

	// Collect document IDs
	TNArray<CString>	documentIDs;
	mInternals->collectionIterate(name, documentType, 0, OV<UInt32>(),
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::addDocumentIDToArray, &documentIDs);

	// Setup
	const	CMDSDocument::Info&	documentInfo = documentCreateInfo(documentType);

	// Iterate document IDs
	for (TArray<CString>::Iterator iterator = documentIDs.getIterator(); iterator; iterator++) {
		// Call proc
		OV<SError>	error = proc(documentInfo.create(*iterator, (CMDSDocumentStorage&) *this), procUserData);
		ReturnErrorIfError(error);
	}

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSDocument::CreateResultInfo> > CMDSSQLite::documentCreate(
		const CMDSDocument::InfoForNew& documentInfoForNew, const TArray<CMDSDocument::CreateInfo>& documentCreateInfos)
//----------------------------------------------------------------------------------------------------------------------
{
	// Setup
	TNArray<CMDSDocument::CreateResultInfo>	documentCreateResultInfos;

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		UniversalTime	universalTime = SUniversalTime::getCurrent();
		for (TArray<CMDSDocument::CreateInfo>::Iterator iterator = documentCreateInfos.getIterator(); iterator;
				iterator++) {
			// Setup
			CString	documentID =
							iterator->getDocumentID().hasValue() ?
									*iterator->getDocumentID() : CUUID().getBase64String();

			// Add document
			(*batch)->documentAdd(documentInfoForNew.getDocumentType(), documentID,
					iterator->getCreationUniversalTime().getValue(universalTime),
					iterator->getModificationUniversalTime().getValue(universalTime),
					OV<CDictionary>(iterator->getPropertyMap()));
			documentCreateResultInfos += CMDSDocument::CreateResultInfo(documentInfoForNew.create(documentID, *this));
		}
	} else {
		// Batch
		Internals::DocumentCreateInfo	documentCreateInfo(*mInternals, documentInfoForNew, documentCreateInfos,
												documentCreateResultInfos);
		mInternals->mDatabaseManager.batch((CMDSSQLiteDatabaseManager::BatchProc) Internals::processDocumentCreate,
				&documentCreateInfo);

		// Call document changed procs
		for (TArray<CMDSDocument::CreateResultInfo>::Iterator iterator = documentCreateResultInfos.getIterator();
				iterator; iterator++)
			// Call proc
			notifyDocumentCreated(iterator->getDocument());
	}

	return TVResult<TArray<CMDSDocument::CreateResultInfo> >(documentCreateResultInfos);
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<UInt32> CMDSSQLite::documentGetCount(const CString& documentType, bool activeOnly) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<UInt32>(getUnknownDocumentTypeError(documentType));
	if (mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()].hasReference())
		return TVResult<UInt32>(getIllegalInBatchError());

	return TVResult<UInt32>(mInternals->mDatabaseManager.documentCount(documentType, activeOnly));
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::documentIterate(const CMDSDocument::Info& documentInfo, const TArray<CString>& documentIDs,
		bool activeOnly, CMDSDocument::Proc proc, void* procUserData) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Register document create info
	((CMDSDocumentStorage&) *this).registerDocumentCreateInfo(documentInfo);

	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentInfo.getDocumentType()))
		return OV<SError>(getUnknownDocumentTypeError(documentInfo.getDocumentType()));

	// Setup
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];

	// Iterate initial document IDs
	TNArray<CString>	documentIDsToCache;
	for (TArray<CString>::Iterator iterator = documentIDs.getIterator(); iterator; iterator++) {
		// Check what we have currently
		OR<MDSBatchDocumentInfo>	batchDocumentInfo =
											batch.hasReference() ?
													(*batch)->documentInfoGet(*iterator) : OR<MDSBatchDocumentInfo>();
		if (batchDocumentInfo.hasReference()) {
			// Have document in batch
			const	OR<I<CMDSSQLiteDocumentBacking> >	documentBacking = batchDocumentInfo->getDocumentBacking();
			if (!activeOnly || !documentBacking.hasReference() || (*documentBacking)->getActive()) {
				// Call proc
				OV<SError>	error = proc(documentInfo.create(*iterator, (CMDSDocumentStorage&) *this), procUserData);
				ReturnErrorIfError(error);
			}
		} else {
			// Check cache
			const	OR<I<CMDSSQLiteDocumentBacking> >	documentBacking =
																mInternals->mDocumentBackingByDocumentID
																		.getDocumentBacking(*iterator);
			if (!documentBacking.hasReference())
				// Will need to retrieve from database
				documentIDsToCache += *iterator;
			else if (!activeOnly || (*documentBacking)->getActive()) {
				// Have active documentBacking in cache
				OV<SError>	error = proc(documentInfo.create(*iterator, (CMDSDocumentStorage&) *this), procUserData);
				ReturnErrorIfError(error);
			}
		}
	}

	// Iterate document IDs not found in batch or cache
	Internals::DocumentBackingDocumentIDsIterateInfo	documentBackingDocumentIDsIterateInfo(documentInfo,
																(CMDSDocumentStorage&) *this, documentIDsToCache,
																activeOnly, proc, procUserData);
	OV<SError>											error =
																mInternals->documentBackingsIterate(
																		documentInfo.getDocumentType(),
																		documentIDsToCache,
																		(CMDSSQLiteDocumentBacking::KeyProc)
																				Internals::
																						processDocumentBackingForDocumentIDs,
																		&documentBackingDocumentIDsIterateInfo);
	ReturnErrorIfError(error);

	// Check if have any that we didn't find
	if (!documentIDsToCache.isEmpty())
		return OV<SError>(getUnknownDocumentIDError(documentIDsToCache[0]));

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::documentIterate(const CMDSDocument::Info& documentInfo, bool activeOnly, CMDSDocument::Proc proc,
		void* procUserData) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Register document create info
	((CMDSDocumentStorage&) *this).registerDocumentCreateInfo(documentInfo);

	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentInfo.getDocumentType()))
		return OV<SError>(getUnknownDocumentTypeError(documentInfo.getDocumentType()));
	if (mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()].hasReference())
		return OV<SError>(getIllegalInBatchError());

	// Iterate document backings
	Internals::DocumentBackingSinceRevisionIterateInfo	documentBackingSinceRevisionIterateInfo(documentInfo,
																(CMDSDocumentStorage&) *this, proc, procUserData);

	return mInternals->documentBackingsIterate(documentInfo.getDocumentType(), 0, OV<UInt32>(), activeOnly,
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::processDocumentBackingForSinceRevision,
			&documentBackingSinceRevisionIterateInfo);
}

//----------------------------------------------------------------------------------------------------------------------
UniversalTime CMDSSQLite::documentCreationUniversalTime(const I<CMDSDocument>& document) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(document->getID()) :
														OR<MDSBatchDocumentInfo>();
	if (batchDocumentInfo.hasReference())
		// In batch
		return batchDocumentInfo->getCreationUniversalTime();
	else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(document->getID()))
		// Being created
		return SUniversalTime::getCurrent();
	else
		// "Idle"
		return (*mInternals->documentBackingGet(document->getDocumentType(), document->getID()))->
				getCreationUniversalTime();
}

//----------------------------------------------------------------------------------------------------------------------
UniversalTime CMDSSQLite::documentModificationUniversalTime(const I<CMDSDocument>& document) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(document->getID()) :
														OR<MDSBatchDocumentInfo>();
	if (batchDocumentInfo.hasReference())
		// In batch
		return batchDocumentInfo->getModificationUniversalTime();
	else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(document->getID()))
		// Being created
		return SUniversalTime::getCurrent();
	else
		// "Idle"
		return (*mInternals->documentBackingGet(document->getDocumentType(), document->getID()))->
				getModificationUniversalTime();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SValue> CMDSSQLite::documentValue(const CString& property, const I<CMDSDocument>& document) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(document->getID()) :
														OR<MDSBatchDocumentInfo>();
	if (batchDocumentInfo.hasReference())
		// In batch
		return batchDocumentInfo->getValue(property);
	else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(document->getID()))
		// Being created
		return mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID[document->getID()]->getOValue(property);
	else
		// "Idle"
		return (*mInternals->documentBackingGet(document->getDocumentType(), document->getID()))->
				getPropertyMap().getOValue(property);
}

//----------------------------------------------------------------------------------------------------------------------
OV<CData> CMDSSQLite::documentData(const CString& property, const I<CMDSDocument>& document) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Retrieve Base64-encoded string
	OV<SValue>	value = documentValue(property, document);
	if (!value.hasValue())
		return OV<CData>();

	return OV<CData>(CData::fromBase64String(value->getString()));
}

//----------------------------------------------------------------------------------------------------------------------
OV<UniversalTime> CMDSSQLite::documentUniversalTime(const CString& property, const I<CMDSDocument>& document) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Get value
	OV<SValue>	value = documentValue(property, document);
	if (!value.hasValue())
		return OV<UniversalTime>();

	OV<SGregorianDate>	gregorianDate = SGregorianDate::getFrom(value->getString());
	if (!gregorianDate.hasValue())
		return OV<UniversalTime>();

	return OV<UniversalTime>(gregorianDate->getUniversalTime());
}

//----------------------------------------------------------------------------------------------------------------------
void CMDSSQLite::documentSet(const CString& property, const OV<SValue>& value, const I<CMDSDocument>& document,
		SetValueKind setValueKind)
//----------------------------------------------------------------------------------------------------------------------
{
	// Setup
	const	CString&	documentType = document->getDocumentType();
	const	CString&	documentID = document->getID();

	// Transform
	OV<SValue>	valueUse;
	if (value.hasValue() && (value->getType() == SValue::kTypeData))
		// Data
		valueUse = OV<SValue>(value->getData().getBase64String());
	else if (value.hasValue() && (setValueKind == kSetValueKindUniversalTime))
		// UniversalTime
		valueUse = OV<SValue>(SValue(SGregorianDate(value->getFloat64()).getString()));
	else
		// Everything else
		valueUse = value;

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		OR<MDSBatchDocumentInfo>	batchDocumentInfo = (*batch)->documentInfoGet(documentID);
		if (batchDocumentInfo.hasReference())
			// Have document in batch
			batchDocumentInfo->set(property, valueUse);
		else {
			// Don't have document in batch
			I<CMDSSQLiteDocumentBacking>	documentBacking =
													mInternals->documentBackingGet(documentType, documentID).getValue();
			(*batch)->documentAdd(documentType, R<I<CMDSSQLiteDocumentBacking> >(documentBacking))
					.set(property, valueUse);
		}
	} else {
		// Check if being created
		const	OR<CDictionary>	propertyMap = mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID[documentID];
		if (propertyMap.hasReference())
			// Being created
			propertyMap->set(property, valueUse);
		else {
			// Update document
			I<CMDSSQLiteDocumentBacking>	documentBacking =
													mInternals->documentBackingGet(documentType, documentID).getValue();
			documentBacking->set(property, valueUse, documentType, mInternals->mDatabaseManager);

			// Update stuffs
			mInternals->update(documentType,
					Internals::UpdatesInfo(
							TSArray<MDSUpdateInfo>(
									MDSUpdateInfo(document, documentBacking->getRevision(), documentBacking->getID(),
											TNSet<CString>(property)))));

			// Call document updated procs
			notifyDocumentUpdated(document, valueUse.hasValue() ? TNSet<CString>(property) : TNSet<CString>(),
					valueUse.hasValue() ? TNSet<CString>() : TNSet<CString>(property));
		}
	}
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocument::AttachmentInfo> CMDSSQLite::documentAttachmentAdd(const CString& documentType,
		const CString& documentID, const CDictionary& info, const CData& content)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<CMDSDocument::AttachmentInfo>(getUnknownDocumentTypeError(documentType));

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		OR<MDSBatchDocumentInfo>	batchDocumentInfo = (*batch)->documentInfoGet(documentID);
		if (batchDocumentInfo.hasReference())
			// Have document in batch
			return TVResult<CMDSDocument::AttachmentInfo>(batchDocumentInfo->attachmentAdd(info, content));
		else {
			// Don't have document in batch
			I<CMDSSQLiteDocumentBacking>	documentBacking =
													mInternals->documentBackingGet(documentType, documentID).getValue();
			return TVResult<CMDSDocument::AttachmentInfo>(
					(*batch)->documentAdd(documentType, R<I<CMDSSQLiteDocumentBacking> >(documentBacking))
							.attachmentAdd(info, content));
		}
	} else {
		// Not in batch
		MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
		if (!documentBacking.hasValue())
			return TVResult<CMDSDocument::AttachmentInfo>(getUnknownDocumentIDError(documentID));

		// Add attachment
		CMDSDocument::AttachmentInfo	attachmentInfo =
												(*documentBacking)->attachmentAdd(documentType, info, content,
														mInternals->mDatabaseManager);

		// Call document attachment created procs
		if (!documentAttachmentCreatedCallbacks(documentType).isEmpty())
			// Create document and notify
			notifyDocumentAttachmentCreated(documentCreateInfo(documentType).create(documentID, *this),
					attachmentInfo.getID(), attachmentInfo);

		return TVResult<CMDSDocument::AttachmentInfo>(attachmentInfo);
	}
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocument::AttachmentInfoByID> CMDSSQLite::documentAttachmentInfoByID(const CString& documentType,
		const CString& documentID)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<CMDSDocument::AttachmentInfoByID>(getUnknownDocumentTypeError(documentType));

	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(documentID) :
														OR<MDSBatchDocumentInfo>();
	if (batchDocumentInfo.hasReference()) {
		// Have document in batch
		const	OR<I<CMDSSQLiteDocumentBacking> >	documentBacking = batchDocumentInfo->getDocumentBacking();

		return TVResult<CMDSDocument::AttachmentInfoByID>(
				batchDocumentInfo->getUpdatedDocumentAttachmentInfoByID(
						documentBacking.hasReference() ?
								(*documentBacking)->getDocumentAttachmentInfoByID() :
								TNDictionary<CMDSDocument::AttachmentInfo>()));
	} else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(documentID))
		// Creating
		return TVResult<CMDSDocument::AttachmentInfoByID>(TNDictionary<CMDSDocument::AttachmentInfo>());
	else {
		// Not in batch
		MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);

		return documentBacking.hasValue() ?
				TVResult<CMDSDocument::AttachmentInfoByID>((*documentBacking)->getDocumentAttachmentInfoByID()) :
				TVResult<CMDSDocument::AttachmentInfoByID>(getUnknownDocumentIDError(documentID));
	}
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CData> CMDSSQLite::documentAttachmentContent(const CString& documentType, const CString& documentID,
		const CString& attachmentID)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<CData>(getUnknownDocumentTypeError(documentType));

	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(documentID) :
														OR<MDSBatchDocumentInfo>();
			OV<CData>					data =
												batchDocumentInfo.hasReference() ?
														batchDocumentInfo->getAttachmentContent(attachmentID) :
														OV<CData>();
	if (data.hasValue())
		// Found
		return TVResult<CData>(*data);
	else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(documentID))
		// Creating
		return TVResult<CData>(getUnknownAttachmentIDError(attachmentID));

	// Get non-batch attachment content
	MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
	if (!documentBacking.hasValue())
		return TVResult<CData>(getUnknownDocumentIDError(documentID));
	if (!(*documentBacking)->getDocumentAttachmentInfoByID().contains(attachmentID))
		return TVResult<CData>(getUnknownAttachmentIDError(attachmentID));

	return TVResult<CData>(
			(*documentBacking)->attachmentContent(documentType, attachmentID, mInternals->mDatabaseManager));
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<OV<UInt32> > CMDSSQLite::documentAttachmentUpdate(const CString& documentType, const CString& documentID,
		const CString& attachmentID, const CDictionary& updatedInfo, const CData& updatedContent)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<OV<UInt32> >(getUnknownDocumentTypeError(documentType));

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		OR<MDSBatchDocumentInfo>	batchDocumentInfo = (*batch)->documentInfoGet(documentID);
		if (batchDocumentInfo.hasReference()) {
			// Have document in batch
			const	OR<I<CMDSSQLiteDocumentBacking> >	documentBacking = batchDocumentInfo->getDocumentBacking();
					CMDSDocument::AttachmentInfoByID	documentAttachmentInfoByID =
																batchDocumentInfo->getUpdatedDocumentAttachmentInfoByID(
																		documentBacking.hasReference() ?
																				(*documentBacking)->
																						getDocumentAttachmentInfoByID() :
																				TNDictionary<
																						CMDSDocument::AttachmentInfo>());
			const	OR<CMDSDocument::AttachmentInfo>	documentAttachmentInfo =
																documentAttachmentInfoByID[attachmentID];
			if (!documentAttachmentInfo.hasReference())
				return TVResult<OV<UInt32> >(getUnknownAttachmentIDError(attachmentID));

			batchDocumentInfo->attachmentUpdate(attachmentID, documentAttachmentInfo->getRevision(), updatedInfo,
					updatedContent);
		} else {
			// Don't have document in batch
			MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
			if (!documentBacking.hasValue())
				return TVResult<OV<UInt32> >(getUnknownDocumentIDError(documentID));

			const	OR<CMDSDocument::AttachmentInfo>	documentAttachmentInfo =
																(*documentBacking)->getDocumentAttachmentInfoByID()
																		[attachmentID];
			if (!documentAttachmentInfo.hasReference())
				return TVResult<OV<UInt32> >(getUnknownAttachmentIDError(attachmentID));

			(*batch)->documentAdd(documentType,
							R<I<CMDSSQLiteDocumentBacking> >(*((I<CMDSSQLiteDocumentBacking>*) &*documentBacking)))
					.attachmentUpdate(attachmentID, documentAttachmentInfo->getRevision(), updatedInfo, updatedContent);
		}

		return TVResult<OV<UInt32> >(OV<UInt32>());
	} else {
		// Not in batch
		MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
		if (!documentBacking.hasValue())
			return TVResult<OV<UInt32> >(getUnknownDocumentIDError(documentID));

		// Retrieve the map into a local as it is returned by value
				CMDSDocument::AttachmentInfoByID	documentAttachmentInfoByID =
															(*documentBacking)->getDocumentAttachmentInfoByID();
		const	OR<CMDSDocument::AttachmentInfo>	documentAttachmentInfo = documentAttachmentInfoByID[attachmentID];
		if (!documentAttachmentInfo.hasReference())
			return TVResult<OV<UInt32> >(getUnknownAttachmentIDError(attachmentID));

		// Update attachment
		OV<UInt32>	revision =
							(*documentBacking)->attachmentUpdate(documentType, attachmentID, updatedInfo,
									updatedContent, mInternals->mDatabaseManager);

		// Call document attachment updated procs
		if (!documentAttachmentUpdatedCallbacks(documentType).isEmpty()) {
			// Note the attachment as it now stands
					CMDSDocument::AttachmentInfoByID	updatedAttachmentInfoByID =
																(*documentBacking)->getDocumentAttachmentInfoByID();
			const	OR<CMDSDocument::AttachmentInfo>	updatedAttachmentInfo =
																updatedAttachmentInfoByID[attachmentID];
			if (updatedAttachmentInfo.hasReference())
				// Create document and notify
				notifyDocumentAttachmentUpdated(documentCreateInfo(documentType).create(documentID, *this),
						attachmentID, *updatedAttachmentInfo);
		}

		return TVResult<OV<UInt32> >(revision);
	}
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::documentAttachmentRemove(const CString& documentType, const CString& documentID,
		const CString& attachmentID)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return OV<SError>(getUnknownDocumentTypeError(documentType));

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		OR<MDSBatchDocumentInfo>	batchDocumentInfo = (*batch)->documentInfoGet(documentID);
		if (batchDocumentInfo.hasReference()) {
			// Have document in batch
			const	OR<I<CMDSSQLiteDocumentBacking> >	documentBacking = batchDocumentInfo->getDocumentBacking();
					CMDSDocument::AttachmentInfoByID	documentAttachmentInfoByID =
																batchDocumentInfo->getUpdatedDocumentAttachmentInfoByID(
																		documentBacking.hasReference() ?
																				(*documentBacking)->
																						getDocumentAttachmentInfoByID() :
																				TNDictionary<
																						CMDSDocument::AttachmentInfo>());
			if (!documentAttachmentInfoByID.contains(attachmentID))
				return OV<SError>(getUnknownAttachmentIDError(attachmentID));

			batchDocumentInfo->attachmentRemove(attachmentID);
		} else {
			// Don't have document in batch
			MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
			if (!documentBacking.hasValue())
				return OV<SError>(getUnknownDocumentIDError(documentID));
			if (!(*documentBacking)->getDocumentAttachmentInfoByID().contains(attachmentID))
				return OV<SError>(getUnknownAttachmentIDError(attachmentID));

			(*batch)->documentAdd(documentType,
							R<I<CMDSSQLiteDocumentBacking> >(*((I<CMDSSQLiteDocumentBacking>*) &*documentBacking)))
					.attachmentRemove(attachmentID);
		}
	} else {
		// Not in batch
		MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
		if (!documentBacking.hasValue())
			return OV<SError>(getUnknownDocumentIDError(documentID));
		if (!(*documentBacking)->getDocumentAttachmentInfoByID().contains(attachmentID))
			return OV<SError>(getUnknownAttachmentIDError(attachmentID));

		// Remove attachment
		(*documentBacking)->attachmentRemove(documentType, attachmentID, mInternals->mDatabaseManager);

		// Call document attachment removed procs
		if (!documentAttachmentRemovedCallbacks(documentType).isEmpty())
			// Create document and notify
			notifyDocumentAttachmentRemoved(documentCreateInfo(documentType).create(documentID, *this), attachmentID);
	}

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::documentRemove(const I<CMDSDocument>& document)
//----------------------------------------------------------------------------------------------------------------------
{
	// Setup
	const	CString&	documentType = document->getDocumentType();
	const	CString&	documentID = document->getID();

	// Check for batch
	const	OR<I<MDSBatch> >	batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
	if (batch.hasReference()) {
		// In batch
		OR<MDSBatchDocumentInfo>	batchDocumentInfo = (*batch)->documentInfoGet(documentID);
		if (batchDocumentInfo.hasReference())
			// Have document in batch
			batchDocumentInfo->remove();
		else {
			// Don't have document in batch
			MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);
			(*batch)->documentAdd(documentType,
							R<I<CMDSSQLiteDocumentBacking> >(*((I<CMDSSQLiteDocumentBacking>*) &*documentBacking)))
					.remove();
		}
	} else {
		// Not in batch
		MDSDocumentBackingResult	documentBacking = mInternals->documentBackingGet(documentType, documentID);

		// Call document removed procs
		notifyDocumentRemoved(document);

		// Remove from stuffs
		mInternals->update(documentType,
				Internals::UpdatesInfo(TNArray<MDSUpdateInfo>(), DMIDArray((*documentBacking)->getID())));

		// Remove
		mInternals->mDatabaseManager.documentRemove(documentType, (*documentBacking)->getID());

		// Remove from cache
		mInternals->mDocumentBackingByDocumentID.remove(TSArray<CString>(documentID));
	}

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::indexRegister(const CString& name, const CString& documentType,
		const OV<TArray<CString> >& relevantProperties, const CDictionary& keysInfo,
		const CMDSDocument::KeysPerformer& documentKeysPerformer)
//----------------------------------------------------------------------------------------------------------------------
{
	// Remove current index if found
	if (mInternals->mIndexByName.contains(name))
		// Remove
		mInternals->mIndexByName.remove(name);

	// Register index
	UInt32	lastRevision =
					mInternals->mDatabaseManager.indexRegister(name, documentType, relevantProperties,
							documentKeysPerformer.getSelector(), keysInfo);

	// Create or re-create index
	I<MDSIndex>	index(
						new MDSIndex(name, documentType, relevantProperties, documentKeysPerformer, keysInfo,
								lastRevision));

	// Add to maps
	mInternals->mIndexByName.set(name, index);
	mInternals->mIndexesByDocumentType.add(documentType, index);

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::indexIterate(const CString& name, const CString& documentType, const TArray<CString>& keys,
		CMDSDocument::KeyProc documentKeyProc, void* documentKeyProcUserData) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSIndex> >	index = mInternals->indexGet(name);
	if (!index.hasValue())
		return OV<SError>(getUnknownIndexError(name));
	if (mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()].hasReference())
		return OV<SError>(getIllegalInBatchError());

	// Bring up to date
	mInternals->indexUpdate(*index, mInternals->getUpdatesInfo(documentType, (*index)->getLastRevision()));

	// Compose map
	TNDictionary<CString>	documentIDByKey;
	mInternals->indexIterate(name, documentType, keys,
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::addDocumentIDToDocumentIDDictionary, &documentIDByKey);

	// Iterate map
	const	CMDSDocument::Info&	documentInfo = documentCreateInfo(documentType);
	for (TDictionary<CString>::Iterator iterator = documentIDByKey.getIterator(); iterator; iterator++)
		// Call proc
		documentKeyProc(iterator.getKey(), documentInfo.create(iterator.getValue(), (CMDSDocumentStorage&) *this),
				documentKeyProcUserData);

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TDictionary<CString> > CMDSSQLite::infoGet(const TArray<CString>& keys) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Collect info
	TNDictionary<CString>	info;
	for (TArray<CString>::Iterator iterator = keys.getIterator(); iterator; iterator++)
		// Update info
		info.set(*iterator, mInternals->mDatabaseManager.infoString(*iterator));

	return TVResult<TDictionary<CString> >(info);
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::infoSet(const TDictionary<CString>& info)
//----------------------------------------------------------------------------------------------------------------------
{
	// Iterate
	for (TDictionary<CString>::Iterator iterator = info.getIterator(); iterator; iterator++)
		// Set
		mInternals->mDatabaseManager.infoSet(iterator.getKey(), OV<CString>(iterator.getValue()));

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::infoRemove(const TArray<CString>& keys)
//----------------------------------------------------------------------------------------------------------------------
{
	// Iterate
	for (TArray<CString>::Iterator iterator = keys.getIterator(); iterator; iterator++)
		// Remove
		mInternals->mDatabaseManager.infoSet(*iterator, OV<CString>());

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TDictionary<CString> > CMDSSQLite::internalGet(const TArray<CString>& keys) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Collect info
	TNDictionary<CString>	info;
	for (TArray<CString>::Iterator iterator = keys.getIterator(); iterator; iterator++)
		// Update info
		info.set(*iterator, mInternals->mDatabaseManager.internalString(*iterator));

	return TVResult<TDictionary<CString> >(info);
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::internalSet(const TDictionary<CString>& info)
//----------------------------------------------------------------------------------------------------------------------
{
	// Iterate
	for (TDictionary<CString>::Iterator iterator = info.getIterator(); iterator; iterator++)
		// Set
		mInternals->mDatabaseManager.internalSet(iterator.getKey(), OV<CString>(iterator.getValue()));

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::batch(BatchProc batchProc, void* userData)
//----------------------------------------------------------------------------------------------------------------------
{
	// Setup
	I<MDSBatch>	batch(new MDSBatch());

	// Store
	mInternals->mBatchByThreadRef.set(CThread::getCurrentRefAsString(), batch);

	// Call proc
	TVResult<EMDSBatchResult>	batchResult = batchProc(userData);
	if (batchResult.hasError()) {
		// Remove
		mInternals->mBatchByThreadRef.remove(CThread::getCurrentRefAsString());

		return OV<SError>(batchResult.getError());
	}

	// Check result
	if (*batchResult == kMDSBatchResultCommit) {
		// Batch changes
		Internals::BatchInfo	batchInfo(*mInternals, *batch);
		mInternals->mDatabaseManager.batch((CMDSSQLiteDatabaseManager::BatchProc) Internals::batch, &batchInfo);

		// Notify - deferred until the database batch (and its settle) completed
		for (TArray<I<CMDSDocument> >::Iterator iterator = batchInfo.getCreatedDocuments().getIterator(); iterator;
				iterator++)
			// Call proc
			notifyDocumentCreated(*iterator);
		for (TArray<CMDSDocument::UpdatedNotificationInfo>::Iterator iterator =
						batchInfo.getUpdatedNotificationInfos().getIterator();
				iterator; iterator++)
			// Call proc
			notifyDocumentUpdated(iterator->getDocument(), iterator->getUpdatedProperties(),
					iterator->getRemovedProperties());
		for (TArray<CMDSDocument::AttachmentNotificationInfo>::Iterator iterator =
						batchInfo.getAttachmentCreatedNotificationInfos().getIterator();
				iterator; iterator++)
			// Call proc
			notifyDocumentAttachmentCreated(iterator->getDocument(), iterator->getAttachmentInfo().getID(),
					iterator->getAttachmentInfo());
		for (TArray<CMDSDocument::AttachmentNotificationInfo>::Iterator iterator =
						batchInfo.getAttachmentUpdatedNotificationInfos().getIterator();
				iterator; iterator++)
			// Call proc
			notifyDocumentAttachmentUpdated(iterator->getDocument(), iterator->getAttachmentInfo().getID(),
					iterator->getAttachmentInfo());
		for (TArray<CMDSDocument::AttachmentRemovedNotificationInfo>::Iterator iterator =
						batchInfo.getAttachmentRemovedNotificationInfos().getIterator();
				iterator; iterator++)
			// Call proc
			notifyDocumentAttachmentRemoved(iterator->getDocument(), iterator->getAttachmentID());
	}

	// Remove
	mInternals->mBatchByThreadRef.remove(CThread::getCurrentRefAsString());

	return OV<SError>();
}

// MARK: CMDSDocumentStorageServer methods

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocumentStorageServer::DocumentRevisionInfosWithTotalCount>
				CMDSSQLite::associationGetDocumentRevisionInfosFrom(
		const CString& name, const CString& fromDocumentID, UInt32 startIndex, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return TVResult<DocumentRevisionInfosWithTotalCount>(getUnknownAssociationError(name));

	// Get count
	OV<UInt32>	totalCount =
						mInternals->mDatabaseManager.associationGetCountFrom(name, fromDocumentID,
								(*association)->getFromDocumentType());
	if (!totalCount.hasValue())
		return TVResult<DocumentRevisionInfosWithTotalCount>(getUnknownDocumentIDError(fromDocumentID));

	// Collect CMDSDocument RevisionInfos
	TNArray<CMDSDocument::RevisionInfo>	documentRevisionInfos;
	OV<SError>							error =
												mInternals->mDatabaseManager.associationIterateDocumentInfosFrom(name,
														fromDocumentID, (*association)->getFromDocumentType(),
														(*association)->getToDocumentType(), startIndex, count,
														DMDocumentInfo::ProcInfo(
																(DMDocumentInfo::ProcInfo::Proc)
																		Internals::
																				addDocumentInfoToDocumentRevisionInfoArray,
																&documentRevisionInfos));
	ReturnValueIfError(error, TVResult<DocumentRevisionInfosWithTotalCount>(*error));

	return TVResult<DocumentRevisionInfosWithTotalCount>(
			DocumentRevisionInfosWithTotalCount(*totalCount, documentRevisionInfos));
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocumentStorageServer::DocumentRevisionInfosWithTotalCount>
				CMDSSQLite::associationGetDocumentRevisionInfosTo(
		const CString& name, const CString& toDocumentID, UInt32 startIndex, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return TVResult<DocumentRevisionInfosWithTotalCount>(getUnknownAssociationError(name));

	// Get count
	OV<UInt32>	totalCount =
						mInternals->mDatabaseManager.associationGetCountTo(name, toDocumentID,
								(*association)->getToDocumentType());
	if (!totalCount.hasValue())
		return TVResult<DocumentRevisionInfosWithTotalCount>(getUnknownDocumentIDError(toDocumentID));

	// Collect CMDSDocument RevisionInfos
	TNArray<CMDSDocument::RevisionInfo>	documentRevisionInfos;
	OV<SError>							error =
												mInternals->mDatabaseManager.associationIterateDocumentInfosTo(name,
														toDocumentID, (*association)->getToDocumentType(),
														(*association)->getFromDocumentType(), startIndex, count,
														DMDocumentInfo::ProcInfo(
																(DMDocumentInfo::ProcInfo::Proc)
																		Internals::
																				addDocumentInfoToDocumentRevisionInfoArray,
																&documentRevisionInfos));
	ReturnValueIfError(error, TVResult<DocumentRevisionInfosWithTotalCount>(*error));

	return TVResult<DocumentRevisionInfosWithTotalCount>(
			DocumentRevisionInfosWithTotalCount(*totalCount, documentRevisionInfos));
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocumentStorageServer::DocumentFullInfosWithTotalCount>
				CMDSSQLite::associationGetDocumentFullInfosFrom(
		const CString& name, const CString& fromDocumentID, UInt32 startIndex, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return TVResult<DocumentFullInfosWithTotalCount>(getUnknownAssociationError(name));

	// Get count
	OV<UInt32>	totalCount =
						mInternals->mDatabaseManager.associationGetCountFrom(name, fromDocumentID,
								(*association)->getFromDocumentType());
	if (!totalCount.hasValue())
		return TVResult<DocumentFullInfosWithTotalCount>(getUnknownDocumentIDError(fromDocumentID));

	// Collect CMDSDocument FullInfos
	TNArray<CMDSDocument::FullInfo>	documentFullInfos;
	OV<SError>						error =
											mInternals->associationIterateFrom(*association, fromDocumentID, startIndex,
													count,
													(CMDSSQLiteDocumentBacking::KeyProc)
															Internals::addDocumentInfoToDocumentFullInfoArray,
													&documentFullInfos);
	ReturnValueIfError(error, TVResult<DocumentFullInfosWithTotalCount>(*error));

	return TVResult<DocumentFullInfosWithTotalCount>(DocumentFullInfosWithTotalCount(*totalCount, documentFullInfos));
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocumentStorageServer::DocumentFullInfosWithTotalCount> CMDSSQLite::associationGetDocumentFullInfosTo(
		const CString& name, const CString& toDocumentID, UInt32 startIndex, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<CMDSAssociation> >	association = mInternals->associationGet(name);
	if (!association.hasValue())
		return TVResult<DocumentFullInfosWithTotalCount>(getUnknownAssociationError(name));

	// Get count
	OV<UInt32>	totalCount =
						mInternals->mDatabaseManager.associationGetCountTo(name, toDocumentID,
								(*association)->getToDocumentType());
	if (!totalCount.hasValue())
		return TVResult<DocumentFullInfosWithTotalCount>(getUnknownDocumentIDError(toDocumentID));

	// Collect CMDSDocument FullInfos
	TNArray<CMDSDocument::FullInfo>	documentFullInfos;
	OV<SError>						error =
											mInternals->associationIterateTo(*association, toDocumentID, startIndex,
													count,
													(CMDSSQLiteDocumentBacking::KeyProc)
															Internals::addDocumentInfoToDocumentFullInfoArray,
													&documentFullInfos);
	ReturnValueIfError(error, TVResult<DocumentFullInfosWithTotalCount>(*error));

	return TVResult<DocumentFullInfosWithTotalCount>(DocumentFullInfosWithTotalCount(*totalCount, documentFullInfos));
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::cacheGetStatus(const CString& name) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSCache> >	cache = mInternals->cacheGet(name);
	if (!cache.hasValue())
		return OV<SError>(getUnknownCacheError(name));

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSDocument::RevisionInfo> > CMDSSQLite::collectionGetDocumentRevisionInfos(const CString& name,
		UInt32 startIndex, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Setup
	OV<I<MDSCollection> >	collection = mInternals->collectionGet(name);

	// Collect CMDSDocument RevisionInfos
	TNArray<CMDSDocument::RevisionInfo>	documentRevisionInfos;
	mInternals->mDatabaseManager.collectionIterateDocumentInfos(name, (*collection)->getDocumentType(), startIndex,
			count,
			DMDocumentInfo::ProcInfo(
					(DMDocumentInfo::ProcInfo::Proc) Internals::addDocumentInfoToDocumentRevisionInfoArray,
					&documentRevisionInfos));

	return TVResult<TArray<CMDSDocument::RevisionInfo> >(documentRevisionInfos);
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSDocument::FullInfo> > CMDSSQLite::collectionGetDocumentFullInfos(const CString& name,
		UInt32 startIndex, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Setup
	OV<I<MDSCollection> >	collection = mInternals->collectionGet(name);

	// Collect CMDSDocument FullInfos
	TNArray<CMDSDocument::FullInfo>	documentFullInfos;
	mInternals->collectionIterate(name, (*collection)->getDocumentType(), startIndex, count,
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::addDocumentInfoToDocumentFullInfoArray, &documentFullInfos);

	return TVResult<TArray<CMDSDocument::FullInfo> >(documentFullInfos);
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSDocument::RevisionInfo> > CMDSSQLite::documentRevisionInfos(const CString& documentType,
		const TArray<CString>& documentIDs) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<TArray<CMDSDocument::RevisionInfo> >(getUnknownDocumentTypeError(documentType));

	// Iterate
	TNArray<CMDSDocument::RevisionInfo>	documentRevisionInfos;
	mInternals->mDatabaseManager.documentInfoIterate(documentType, documentIDs,
			DMDocumentInfo::ProcInfo(
					(DMDocumentInfo::ProcInfo::Proc) Internals::addDocumentInfoToDocumentRevisionInfoArray,
					&documentRevisionInfos));

	return TVResult<TArray<CMDSDocument::RevisionInfo> >(documentRevisionInfos);
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocumentStorageServer::DocumentRevisionInfosWithTotalCount> CMDSSQLite::documentRevisionInfos(
		const CString& documentType, UInt32 sinceRevision, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<DocumentRevisionInfosWithTotalCount>(getUnknownDocumentTypeError(documentType));

	// Get count
	UInt32	totalCount = mInternals->mDatabaseManager.documentCount(documentType, sinceRevision);

	// Iterate
	TNArray<CMDSDocument::RevisionInfo>	documentRevisionInfos;
	mInternals->mDatabaseManager.documentInfoIterate(documentType, sinceRevision, count, false,
			DMDocumentInfo::ProcInfo(
					(DMDocumentInfo::ProcInfo::Proc) Internals::addDocumentInfoToDocumentRevisionInfoArray,
					&documentRevisionInfos));

	return TVResult<DocumentRevisionInfosWithTotalCount>(
			DocumentRevisionInfosWithTotalCount(totalCount, documentRevisionInfos));
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSDocument::FullInfo> > CMDSSQLite::documentFullInfos(const CString& documentType,
		const TArray<CString>& documentIDs) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<TArray<CMDSDocument::FullInfo> >(getUnknownDocumentTypeError(documentType));

	// Iterate initial document IDs
	TNArray<CMDSDocument::FullInfo>	documentFullInfos;
	TNArray<CString>				documentIDsToCache;
	for (TArray<CString>::Iterator iterator = documentIDs.getIterator(); iterator; iterator++) {
		// Check what we have currently
		OR<I<CMDSSQLiteDocumentBacking> >	documentBacking =
													mInternals->mDocumentBackingByDocumentID.getDocumentBacking(
															*iterator);
		if (documentBacking.hasReference())
			// Have Document Backing in cache
			documentFullInfos += (*documentBacking)->getDocumentFullInfo();
		else
			// Will need to retrieve from database
			documentIDsToCache += (*iterator);
	}

	// Iterate documentIDs not found in cache
	Internals::DocumentBackingDocumentIDsIterateInfo	documentBackingDocumentIDsIterateInfo(documentFullInfos,
																documentIDsToCache);
	mInternals->documentBackingsIterate(documentType, documentIDsToCache,
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::processDocumentBackingForDocumentIDs,
			&documentBackingDocumentIDsIterateInfo);

	// Check if have any that we didn't find
	if (!documentIDsToCache.isEmpty())
		return TVResult<TArray<CMDSDocument::FullInfo> >(getUnknownDocumentIDError(documentIDsToCache[0]));

	return TVResult<TArray<CMDSDocument::FullInfo> >(documentFullInfos);
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<CMDSDocumentStorageServer::DocumentFullInfosWithTotalCount> CMDSSQLite::documentFullInfos(
		const CString& documentType, UInt32 sinceRevision, const OV<UInt32>& count) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<DocumentFullInfosWithTotalCount>(getUnknownDocumentTypeError(documentType));

	// Get count
	UInt32	totalCount = mInternals->mDatabaseManager.documentCount(documentType, sinceRevision);

	// Iterate document backings
	TNArray<CMDSDocument::FullInfo>	documentFullInfos;
	mInternals->documentBackingsIterate(documentType, sinceRevision, count, false,
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::addDocumentInfoToDocumentFullInfoArray, &documentFullInfos);

	return TVResult<DocumentFullInfosWithTotalCount>(DocumentFullInfosWithTotalCount(totalCount, documentFullInfos));
}

//----------------------------------------------------------------------------------------------------------------------
OV<SInt64> CMDSSQLite::documentIntegerValue(const CString& documentType, const I<CMDSDocument>& document,
		const CString& property) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(document->getID()) :
														OR<MDSBatchDocumentInfo>();

	// Check for batch
	OV<SValue>	value;
	if (batchDocumentInfo.hasReference())
		// In batch
		value = batchDocumentInfo->getValue(property);
	else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(document->getID()))
		// Being created
		value = mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID[document->getID()]->getValue(property);
	else
		// "Idle"
		value = (*mInternals->documentBackingGet(documentType, document->getID()))->getValue(property);

	return (value.hasValue() && value->canCoerceToType(SValue::kTypeSInt64)) ?
			OV<SInt64>(value->getSInt64()) : OV<SInt64>();
}

//----------------------------------------------------------------------------------------------------------------------
OV<CString> CMDSSQLite::documentStringValue(const CString& documentType, const I<CMDSDocument>& document,
		const CString& property) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Check for batch
	const	OR<I<MDSBatch> >			batch = mInternals->mBatchByThreadRef[CThread::getCurrentRefAsString()];
			OR<MDSBatchDocumentInfo>	batchDocumentInfo =
												batch.hasReference() ?
														(*batch)->documentInfoGet(document->getID()) :
														OR<MDSBatchDocumentInfo>();

	// Check for batch
	OV<SValue>	value;
	if (batchDocumentInfo.hasReference())
		// In batch
		value = batchDocumentInfo->getValue(property);
	else if (mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID.contains(document->getID()))
		// Being created
		value = mInternals->mDocumentsBeingCreatedPropertyMapByDocumentID[document->getID()]->getValue(property);
	else
		// "Idle"
		value = (*mInternals->documentBackingGet(documentType, document->getID()))->getValue(property);

	return (value.hasValue() && (value->getType() == SValue::kTypeString)) ?
			OV<CString>(value->getString()) : OV<CString>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TArray<CMDSDocument::FullInfo> > CMDSSQLite::documentUpdate(const CString& documentType,
		const TArray<CMDSDocument::UpdateInfo>& documentUpdateInfos)
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	if (!mInternals->mDatabaseManager.documentTypeIsKnown(documentType))
		return TVResult<TArray<CMDSDocument::FullInfo> >(getUnknownDocumentTypeError(documentType));

	// Batch changes
	TNArray<CMDSDocument::FullInfo>			documentFullInfos;
	CMDSDocument::UpdatedNotificationInfos	updatedNotificationInfos;
	Internals::DocumentUpdateInfo			documentUpdateInfo(*mInternals, documentType, documentUpdateInfos,
													documentFullInfos, updatedNotificationInfos);
	mInternals->mDatabaseManager.batch((CMDSSQLiteDatabaseManager::BatchProc) Internals::documentUpdate,
			&documentUpdateInfo);

	// Notify - deferred until the database batch (and its settle) completed
	for (TArray<CMDSDocument::UpdatedNotificationInfo>::Iterator iterator = updatedNotificationInfos.getIterator();
			iterator; iterator++)
		// Call proc
		notifyDocumentUpdated(iterator->getDocument(), iterator->getUpdatedProperties(),
				iterator->getRemovedProperties());

	return TVResult<TArray<CMDSDocument::FullInfo> >(documentFullInfos);
}

//----------------------------------------------------------------------------------------------------------------------
OV<SError> CMDSSQLite::indexGetStatus(const CString& name) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSIndex> >	index = mInternals->indexGet(name);
	if (!index.hasValue())
		return OV<SError>(getUnknownIndexError(name));

	return OV<SError>();
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TDictionary<CMDSDocument::RevisionInfo> > CMDSSQLite::indexGetDocumentRevisionInfos(const CString& name,
		const TArray<CString>& keys) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSIndex> >	index = mInternals->indexGet(name);
	if (!index.hasValue())
		return TVResult<TDictionary<CMDSDocument::RevisionInfo> >(getUnknownIndexError(name));

	// Compose CMDSDocument RevisionInfo map
	TNDictionary<CMDSDocument::RevisionInfo>	documentRevisionInfoByKey;
	mInternals->mDatabaseManager.indexIterateDocumentInfos(name, (*index)->getDocumentType(), keys,
			DMDocumentInfo::KeyProcInfo(
					(DMDocumentInfo::KeyProcInfo::Proc) Internals::addDocumentInfoToDocumentRevisionInfoDictionary,
					&documentRevisionInfoByKey));

	return TVResult<TDictionary<CMDSDocument::RevisionInfo> >(documentRevisionInfoByKey);
}

//----------------------------------------------------------------------------------------------------------------------
TVResult<TDictionary<CMDSDocument::FullInfo> > CMDSSQLite::indexGetDocumentFullInfos(const CString& name,
		const TArray<CString>& keys) const
//----------------------------------------------------------------------------------------------------------------------
{
	// Validate
	OV<I<MDSIndex> >	index = mInternals->indexGet(name);
	if (!index.hasValue())
		return TVResult<TDictionary<CMDSDocument::FullInfo> >(getUnknownIndexError(name));

	// Compose CMDSDocument FullInfo map
	TNDictionary<CMDSDocument::FullInfo>	documentFullInfoByKey;
	mInternals->indexIterate(name, (*index)->getDocumentType(), keys,
			(CMDSSQLiteDocumentBacking::KeyProc) Internals::addDocumentInfoToDocumentFullInfoDictionary,
			&documentFullInfoByKey);

	return TVResult<TDictionary<CMDSDocument::FullInfo> >(documentFullInfoByKey);
}
