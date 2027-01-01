// Crux CI on Jenkins: a thin wrapper around scripts/ci/run-tier.sh (docs/ci.md#jenkins).
//
// A Multibranch Pipeline builds branches and change requests. The tier comes from the build:
// a branch build runs fast, a change request full, the default branch full after a merge, and the
// nightly timer on the default branch runs nightly. The TIER parameter overrides it.
// The pipeline has nine stages in a fixed order. stageModes() below sets each one to blocking,
// warning or off (docs/ci.md#stage-switches). Every job stage runs in the CI image of
// scripts/ci/jenkins/ci-image.sh (docs/ci.md#ci-image) and runs one job of scripts/ci/checks.toml
// through scripts/ci/jenkins/run-job.sh. The web stages need an agent labelled crux-web with
// Node.js and Google Chrome. The framework-devcontainer stage builds the Dev Container image itself,
// so it runs on an agent labelled docker with Docker and Python 3.11 or later (docs/ci.md#jenkins).
// Code Analysis and Quality Gate send the first-party C code to SonarCloud (docs/ci.md#sonarcloud).
// Publish, provisional, sends the build's JUnit reports and SBOMs, and development images when their
// package is named, to an internal Azure Artifacts development feed from main builds only, once its
// settings are set, on an agent labelled azure-cli (docs/ci.md#azure-artifacts).
// Organisation values come from the Jenkins environment; this file holds none.

// Stage switches: the one place that sets each stage (docs/ci.md#stage-switches).
//   blocking  a failure fails the stage and the build
//   warning   a failure marks the stage and the build UNSTABLE (yellow); the build goes on
//   off       the stage is skipped (grey), and the build is marked UNSTABLE if the stage has content
// A stage listed in stagesWithoutContent() has no steps yet: it must stay off.
def stageModes() {
    return [
        'Checkout'        : 'blocking',
        'Prepare CI Image': 'blocking',
        'Build and Test'  : 'blocking',
        'Code Analysis'   : 'warning',
        'Quality Gate'    : 'warning',
        'Security Scan'   : 'off',
        'Package'         : 'off',
        'Sign'            : 'off',
        'Publish'         : 'warning',
    ]
}

def stagesWithoutContent() {
    return ['Security Scan', 'Package', 'Sign']
}

// The nine stages in their order. stageModes() must set each of them and nothing else.
def stageNames() {
    return ['Checkout', 'Prepare CI Image', 'Build and Test', 'Code Analysis', 'Quality Gate',
            'Security Scan', 'Package', 'Sign', 'Publish']
}

// Checks every switch. stageOn() calls it, so the when of Checkout, the first stage, fails the
// build on a wrong switch before any stage runs, whether Checkout itself is on or off.
def checkStageSwitches() {
    def modes = stageModes()
    for (String name in modes.keySet()) {
        if (!(name in stageNames())) {
            error("Stage switch '${name}' names no stage. Use the names of stageNames(). See docs/ci.md#stage-switches.")
        }
    }
    for (String name in stageNames()) {
        stageMode(name)
    }
}

// The stage's mode, after checking its switch.
def stageMode(String name) {
    String mode = stageModes()[name]
    if (!(mode in ['blocking', 'warning', 'off'])) {
        error("Stage switch for '${name}' is '${mode}'. Set it to blocking, warning or off in stageModes(). See docs/ci.md#stage-switches.")
    }
    if (mode != 'off' && name in stagesWithoutContent()) {
        error("Stage '${name}' has no content yet, so it cannot be ${mode}. Set it to off in stageModes(). See docs/ci.md#stage-switches.")
    }
    return mode
}

def stageOn(String name) {
    checkStageSwitches()
    return stageMode(name) != 'off'
}

// Runs body under the stage's switch. In warning mode a failure marks the stage and the build
// UNSTABLE instead of failing them; an abort or timeout still stops the build.
def gated(String name, Closure body) {
    if (stageMode(name) == 'warning') {
        catchError(buildResult: 'UNSTABLE', stageResult: 'UNSTABLE', catchInterruptions: false,
                   message: "Stage '${name}' failed in warning mode; the build goes on as UNSTABLE. See docs/ci.md#stage-switches.") {
            body()
        }
    } else {
        body()
    }
}

// A stage without content stops here, so it can never pass.
def noContent(String name) {
    error("Stage '${name}' has no content yet. See docs/ci.md#stage-switches.")
}

// Prints every stage's switch, and marks the build UNSTABLE for each stage with content that is
// off, so a build with a stage switched off is never green.
def reportStageSwitches() {
    def modes = stageModes()
    String text = 'Stage switches (docs/ci.md#stage-switches):'
    for (String name in modes.keySet()) {
        String note = name in stagesWithoutContent() ? ' (no content yet)' : ''
        text += "\n  ${name}: ${modes[name]}${note}"
    }
    echo(text)
    for (String name in modes.keySet()) {
        if (modes[name] == 'off' && !(name in stagesWithoutContent())) {
            unstable("Stage '${name}' is off, so its checks did not run. Set it to blocking or warning in stageModes(). See docs/ci.md#stage-switches.")
        }
    }
}

// Runs one repository script of scripts/ci/jenkins under the stage's switch, then removes the
// stage's workspace.
def runScript(String name, String script) {
    try {
        gated(name) {
            sh script
        }
    } finally {
        deleteDir()
    }
}

// Runs script on the agent with the registry login and the organisation CA of the image settings
// (docs/ci.md#ci-image), and returns its standard output. The CA file exists only during script.
def imageScript(String script) {
    String registry = (env.CRUX_CI_REGISTRY ?: '').trim()
    String out = ''
    if (registry) {
        docker.withRegistry("https://${registry.tokenize('/')[0]}", (env.CRUX_CI_REGISTRY_CREDENTIALS ?: '').trim()) {
            out = caScript(script)
        }
    } else {
        out = caScript(script)
    }
    return out
}

def caScript(String script) {
    String ca = (env.CRUX_CI_ORG_CA_CREDENTIALS ?: '').trim()
    String out = ''
    if (ca) {
        withCredentials([file(credentialsId: ca, variable: 'CRUX_CI_ORG_CA_FILE')]) {
            out = sh(returnStdout: true, script: script).trim()
        }
    } else {
        out = sh(returnStdout: true, script: script).trim()
    }
    return out
}

// Prepare CI Image: pulls or builds the CI image, pushes a new one, records its digest in
// build/ci/ci-image.txt, and hands its reference to the later stages.
def prepareImage(String name) {
    try {
        gated(name) {
            env.CRUX_CI_IMAGE = imageScript('scripts/ci/jenkins/ci-image.sh prepare')
        }
    } finally {
        archiveArtifacts allowEmptyArchive: true, artifacts: 'build/ci/ci-image.txt'
        deleteDir()
    }
}

// Runs body in the CI image: the reference that Prepare CI Image handed on, pulled or built on
// this agent when missing. Docker Pipeline runs the container as the agent's user and does not pass
// the agent's HOME, so the image may not know that user. The cache is therefore a folder that the
// agent's user owns on the agent, and HOME is the stage folder (docs/ci.md#jenkins). No credential
// enters the container.
def inImage(Closure body) {
    String image = imageScript('scripts/ci/jenkins/ci-image.sh ensure')
    String cache = sh(returnStdout: true, script: 'scripts/ci/jenkins/cache-dir.sh').trim()
    String stage = stageFolder(pwd())
    docker.image(image).inside("${bindMount(cache, '/opt/crux-cache')} ${bindMount(stage, stage)}") {
        withEnv(["HOME=${stage}"]) {
            body()
        }
    }
}

// Docker Pipeline mounts only the workspace, <stage workspace>/crux. The job writes its tools and
// the west workspace one level up, in the stage folder, so inImage mounts it at the same path.
def stageFolder(String workspace) {
    return workspace.substring(0, workspace.lastIndexOf('/'))
}

// A bind mount for inside(), single-quoted for its tokenizer, with the rw,z options that Docker
// Pipeline gives its own mounts: z relabels the folder for the container on an SELinux agent.
def bindMount(String host, String container) {
    if (host.contains("'")) {
        error("The agent folder ${host} contains a single quote, which Docker Pipeline cannot pass. Rename the job or folder, or set CRUX_CI_AGENT_CACHE. See docs/ci.md#jenkins.")
    }
    return "-v '${host}:${container}:rw,z'"
}

// Runs one job under the stage's switch, publishes its JUnit report and logs, and archives the SBOMs
// that its checks write (docs/ci.md#archived-files), then removes the stage's workspace, which also
// holds the west workspace of the build. A job whose tier selects no
// check marks its stage NOT_BUILT and skips the job's set-up. A web job, and the framework job that
// builds the Dev Container image, run on their agent, not in the CI image.
def runJob(String job) {
    runJob(job, 'Build and Test', env.TIER, true)
}

def runWebJob(String job) {
    runJob(job, 'Build and Test', env.TIER, false)
}

def runAgentJob(String job) {
    runJob(job, 'Build and Test', env.TIER, false)
}

def runJob(String job, String name, String tier, boolean image) {
    try {
        gated(name) {
            if (image) {
                inImage { selectAndRun(job, tier) }
            } else {
                selectAndRun(job, tier)
            }
        }
    } finally {
        junit allowEmptyResults: true, testResults: 'build/ci/*.junit.xml'
        archiveArtifacts allowEmptyArchive: true, artifacts: 'build/ci/**,build/base/spdx/**,build/zephyr/core-product/spdx/**,build/zephyr/core-product/spdx3/**,web/crux-web.cdx.json'
        dir('..') {
            deleteDir()
        }
    }
}

def selectAndRun(String job, String tier) {
    withEnv(["TIER=${tier}"]) {
        String count = sh(returnStdout: true, script: "scripts/ci/run-tier.sh \"\$TIER\" --job ${job} --count").trim()
        if (count == '0') {
            // Nothing selected: the stage shows as not built, never green; the build result stays as it is.
            catchError(buildResult: 'SUCCESS', stageResult: 'NOT_BUILT') {
                error("Job ${job} has no check selected in tier ${tier}, so its stage did not run. See docs/ci.md#stage-switches.")
            }
        } else {
            sh "scripts/ci/jenkins/run-job.sh ${job}"
        }
    }
}

// Runs suites that no tier selects, under the switch of Build and Test (docs/ci.md#wolf-suites). Their build
// output has wolf code, so the stage archives nothing and removes its workspace with the west workspace.
def runOptionalSuites(String suites) {
    try {
        gated('Build and Test') {
            inImage { sh "scripts/ci/${suites}.sh" }
        }
    } finally {
        dir('..') {
            deleteDir()
        }
    }
}

// The gate mode of the SonarCloud settings: scanner (default) or webhook (docs/ci.md#sonarcloud).
def sonarGateMode() {
    return (env.CRUX_SONAR_GATE_MODE ?: 'scanner').trim()
}

// Code Analysis: Host coverage and the SonarCloud analysis in the CI image. Without the settings
// scripts/ci/jenkins/sonar.sh fails after Host coverage, so the stage is never green without an
// analysis. The gate status of scanner mode goes to the Quality Gate stage.
def runAnalysis(String name) {
    try {
        gated(name) {
            inImage {
                String token = (env.CRUX_SONAR_CREDENTIALS ?: '').trim()
                String server = (env.CRUX_SONAR_SERVER ?: '').trim()
                if (sonarGateMode() == 'webhook' && server) {
                    withSonarQubeEnv(server) { sh 'scripts/ci/jenkins/sonar.sh' }
                } else if (sonarGateMode() != 'webhook' && token) {
                    withCredentials([string(credentialsId: token, variable: 'SONAR_TOKEN')]) { sh 'scripts/ci/jenkins/sonar.sh' }
                } else {
                    sh 'scripts/ci/jenkins/sonar.sh'
                }
            }
        }
    } finally {
        if (fileExists('build/ci/sonar/quality-gate.txt')) {
            env.CRUX_SONAR_GATE = readFile('build/ci/sonar/quality-gate.txt').trim()
        }
        junit allowEmptyResults: true, testResults: 'build/ci/*.junit.xml'
        archiveArtifacts allowEmptyArchive: true, artifacts: 'build/ci/**'
        dir('..') {
            deleteDir()
        }
    }
}

// Quality Gate: passes only on a gate status OK of this build's analysis. Scanner mode reads the
// status that Code Analysis handed on; webhook mode asks the SonarQube plugin.
def runQualityGate(String name) {
    gated(name) {
        if (sonarGateMode() == 'webhook') {
            timeout(time: 15, unit: 'MINUTES') {
                def gate = waitForQualityGate()
                if (gate.status != 'OK') {
                    error("The quality gate is ${gate.status}. Open the analysis in SonarCloud and fix the new issues. See docs/ci.md#sonarcloud.")
                }
            }
        } else if (!env.CRUX_SONAR_GATE) {
            error("No analysis result reached the Quality Gate stage, so the gate is unknown. Read the log of Code Analysis / sonar. See docs/ci.md#sonarcloud.")
        } else if (env.CRUX_SONAR_GATE != 'OK') {
            error("The quality gate is ${env.CRUX_SONAR_GATE}. Open the analysis in SonarCloud and fix the new issues. See docs/ci.md#sonarcloud.")
        }
    }
}

// Why Publish has nothing to do in this build, or '' when it publishes: only a build of the default
// branch publishes, never a change request (forks included), and only with every setting set.
def publishSkipReason() {
    if (env.BRANCH_NAME != 'main' || env.CHANGE_ID) {
        return "Publish runs only in builds of the main branch, and this is ${env.CHANGE_ID ? 'a change request' : 'another branch'}"
    }
    Map settings = [
        'CRUX_AZURE_ARTIFACTS_ORGANIZATION': env.CRUX_AZURE_ARTIFACTS_ORGANIZATION,
        'CRUX_AZURE_ARTIFACTS_FEED': env.CRUX_AZURE_ARTIFACTS_FEED,
        'CRUX_AZURE_ARTIFACTS_PACKAGE': env.CRUX_AZURE_ARTIFACTS_PACKAGE,
        'CRUX_AZURE_ARTIFACTS_CREDENTIALS': env.CRUX_AZURE_ARTIFACTS_CREDENTIALS,
    ]
    String missing = ''
    for (String key in settings.keySet()) {
        if (!(settings[key] ?: '').trim()) {
            missing += " ${key}"
        }
    }
    return missing ? "Azure Artifacts is not set up (unset:${missing})" : ''
}

// Builds the development images in the CI image and keeps them for the publish step in a stash, which
// ends with the build. They are never archived: only the internal feed may hold them
// (docs/ci.md#azure-artifacts).
def buildDevImage() {
    node('') {
        ws("crux-ci/${env.BUILD_TAG}/publish-image/crux") {
            try {
                checkout scm
                inImage { sh 'scripts/ci/jenkins/build-dev-image.sh build/publish/images' }
                stash name: 'dev-image', includes: 'build/publish/images/**'
            } finally {
                dir('..') {
                    deleteDir()
                }
            }
        }
    }
}

// Publish (provisional): builds the development images when their package is named, copies this
// build's archive to the agent and lets scripts/ci/jenkins/publish-azure-artifacts.sh send its JUnit
// reports and SBOMs, and the images, to Azure Artifacts as Universal Packages. A build with nothing
// to publish marks the stage NOT_BUILT before it takes an agent. In a node block checkout returns
// the SCM variables without setting them, so the commit is passed on. The token is bound only around
// the script, on the agent: never in a job container.
def runPublish(String name) {
    gated(name) {
        String skip = publishSkipReason()
        if (skip) {
            catchError(buildResult: 'SUCCESS', stageResult: 'NOT_BUILT') {
                error("${skip}, so nothing was published. See docs/ci.md#azure-artifacts.")
            }
            return
        }
        boolean images = (env.CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE ?: '').trim() as boolean
        if (images) {
            buildDevImage()
        }
        node('azure-cli') {
            try {
                deleteDir()  // an aborted build can leave files on the agent
                def scmVars = checkout scm
                unarchive mapping: ['**': 'build/publish/archive/']
                if (images) {
                    unstash 'dev-image'
                }
                withEnv(["GIT_COMMIT=${scmVars.GIT_COMMIT ?: ''}"]) {
                    withCredentials([string(credentialsId: env.CRUX_AZURE_ARTIFACTS_CREDENTIALS.trim(), variable: 'AZURE_DEVOPS_EXT_PAT')]) {
                        sh 'scripts/ci/jenkins/publish-azure-artifacts.sh build/publish/archive build/publish/images'
                    }
                }
            } finally {
                deleteDir()
            }
        }
    }
}

pipeline {
    agent none
    parameters {
        choice(name: 'TIER', choices: ['auto', 'fast', 'full', 'nightly'],
               description: 'CI tier (docs/ci.md). auto decides from the build.')
        string(name: 'BASE', defaultValue: '',
               description: 'Compare the change with this ref or commit (docs/ci.md). Empty: derived from the build.')
        booleanParam(name: 'REBUILD_IMAGE', defaultValue: false,
                     description: 'Rebuild the CI image without the layer cache (docs/ci.md#ci-image).')
        booleanParam(name: 'WOLF_SUITES', defaultValue: false,
                     description: 'Also run the suites that need wolfSSL and wolfSSH (docs/ci.md#wolf-suites).')
    }
    triggers {
        cron(env.BRANCH_NAME == 'main' ? 'H 2 * * *' : '')
    }
    options {
        disableConcurrentBuilds(abortPrevious: env.BRANCH_NAME != 'main')
        timeout(time: 3, unit: 'HOURS')
        buildDiscarder(logRotator(numToKeepStr: '30'))
    }
    environment {
        TIER = "${params.TIER ?: 'auto'}"
        CRUX_CI_BASE = "${params.BASE ?: ''}"
        CRUX_CI_IMAGE_REBUILD = "${params.REBUILD_IMAGE ? '1' : '0'}"
        // Only the default branch pushes the CI image; other builds pull it or build it on the agent.
        CRUX_CI_IMAGE_PUSH = "${env.BRANCH_NAME == 'main' ? '1' : '0'}"
        CRUX_CI_TRIGGER = "${currentBuild.getBuildCauses('hudson.triggers.TimerTrigger$TimerTriggerCause') ? 'timer' : ''}"
        CRUX_CACHE_DIR = '/opt/crux-cache'
        SDK_VERSION = '1.0.1'
        ZEPHYR_SDK_INSTALL_DIR = '/opt/crux-cache/sdk/zephyr-sdk-1.0.1'
        CLANG_FORMAT = 'clang-format'
        CC = 'clang-18'
        CXX = 'clang++-18'
    }
    stages {
        stage('Checkout') {
            when { beforeAgent true; expression { stageOn('Checkout') } }
            agent any
            steps { script { runScript('Checkout', 'scripts/ci/jenkins/pre-check.sh') } }
        }
        stage('Prepare CI Image') {
            when { beforeAgent true; expression { stageOn('Prepare CI Image') } }
            agent any
            steps { script { prepareImage('Prepare CI Image') } }
        }
        stage('Build and Test') {
            when { beforeAgent true; expression { stageOn('Build and Test') } }
            parallel {
                stage('host') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/host/crux" } }
                    steps { script { runJob('host') } }
                }
                stage('host-build-tests') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/host-build-tests/crux" } }
                    steps { script { runJob('host-build-tests') } }
                }
                stage('host-build-tests-large') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/host-build-tests-large/crux" } }
                    steps { script { runJob('host-build-tests-large') } }
                }
                stage('zephyr-emmc') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-emmc/crux" } }
                    steps { script { runJob('zephyr-emmc') } }
                }
                stage('zephyr-storage') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-storage/crux" } }
                    steps { script { runJob('zephyr-storage') } }
                }
                stage('zephyr-file') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-file/crux" } }
                    steps { script { runJob('zephyr-file') } }
                }
                stage('zephyr-smoke') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-smoke/crux" } }
                    steps { script { runJob('zephyr-smoke') } }
                }
                stage('zephyr-integration') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-integration/crux" } }
                    steps { script { runJob('zephyr-integration') } }
                }
                stage('zephyr-runtime') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-runtime/crux" } }
                    steps { script { runJob('zephyr-runtime') } }
                }
                stage('zephyr-system') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-system/crux" } }
                    steps { script { runJob('zephyr-system') } }
                }
                stage('zephyr-io') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-io/crux" } }
                    steps { script { runJob('zephyr-io') } }
                }
                stage('psa-crypto') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/psa-crypto/crux" } }
                    steps { script { runJob('psa-crypto') } }
                }
                stage('psa-management') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/psa-management/crux" } }
                    steps { script { runJob('psa-management') } }
                }
                stage('hab-signing') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/hab-signing/crux" } }
                    steps { script { runJob('hab-signing') } }
                }
                stage('docs') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/docs/crux" } }
                    steps { script { runJob('docs') } }
                }
                // A parallel stage of its own, so no other job's failure stops the secret scan.
                stage('secret-scan') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/secret-scan/crux" } }
                    steps { script { runJob('secret-scan') } }
                }
                // The one coverage gate (ADR-0009 T12) blocks here, for the tier of the build. The
                // sonar stage of Code Analysis runs the job again for its report, in warning mode.
                stage('coverage-host') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/coverage-host/crux" } }
                    steps { script { runJob('coverage-host') } }
                }
                stage('coverage-native-sim') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/coverage-native-sim/crux" } }
                    steps { script { runJob('coverage-native-sim') } }
                }
                stage('web-specification') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-specification/crux" } }
                    steps { script { runWebJob('web-specification') } }
                }
                stage('web-client') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-client/crux" } }
                    steps { script { runWebJob('web-client') } }
                }
                stage('web-browser') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-browser/crux" } }
                    steps { script { runWebJob('web-browser') } }
                }
                stage('web-angular') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-angular/crux" } }
                    steps { script { runWebJob('web-angular') } }
                }
                stage('framework-tooling') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-tooling/crux" } }
                    steps { script { runJob('framework-tooling') } }
                }
                stage('framework-pins') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-pins/crux" } }
                    steps { script { runJob('framework-pins') } }
                }
                stage('framework-host-OFF') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-host-OFF/crux" } }
                    steps { script { runJob('framework-host-OFF') } }
                }
                stage('framework-host-ON') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-host-ON/crux" } }
                    steps { script { runJob('framework-host-ON') } }
                }
                stage('framework-boundary') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-boundary/crux" } }
                    steps { script { runJob('framework-boundary') } }
                }
                stage('framework-patch-style') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-patch-style/crux" } }
                    steps { script { runJob('framework-patch-style') } }
                }
                stage('framework-minimal') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-minimal/crux" } }
                    steps { script { runJob('framework-minimal') } }
                }
                stage('framework-base') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-base/crux" } }
                    steps { script { runJob('framework-base') } }
                }
                stage('framework-static') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-static/crux" } }
                    steps { script { runJob('framework-static') } }
                }
                stage('framework-budget-minimal') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-budget-minimal/crux" } }
                    steps { script { runJob('framework-budget-minimal') } }
                }
                stage('framework-budget-base') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-budget-base/crux" } }
                    steps { script { runJob('framework-budget-base') } }
                }
                stage('framework-devcontainer') {
                    agent { node { label 'docker'; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-devcontainer/crux" } }
                    steps { script { runAgentJob('framework-devcontainer') } }
                }
                stage('framework-rebuild') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-rebuild/crux" } }
                    steps { script { runJob('framework-rebuild') } }
                }
                stage('framework-release') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-release/crux" } }
                    steps { script { runJob('framework-release') } }
                }
                stage('framework-product-integration') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-product-integration/crux" } }
                    steps { script { runJob('framework-product-integration') } }
                }
                stage('framework-template') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/framework-template/crux" } }
                    steps { script { runJob('framework-template') } }
                }
                // Off unless a person sets the parameter: default CI selects no wolf stack.
                stage('wolf-suites') {
                    when { beforeAgent true; expression { params.WOLF_SUITES } }
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/wolf-suites/crux" } }
                    steps { script { runOptionalSuites('wolf-suites') } }
                }
            }
        }
        stage('Code Analysis') {
            when { beforeAgent true; expression { stageOn('Code Analysis') } }
            parallel {
                // Host coverage on every build for the SonarCloud analysis. The coverage-host job's
                // checks are in the full tier, so sonar.sh runs the job with the nightly tier to cover
                // fast branch builds too (docs/ci.md#sonarcloud). Its gate blocks in Build and Test.
                stage('sonar') {
                    agent { node { label ''; customWorkspace "crux-ci/${env.BUILD_TAG}/sonar/crux" } }
                    steps { script { runAnalysis('Code Analysis') } }
                }
            }
        }
        stage('Quality Gate') {
            when { beforeAgent true; expression { stageOn('Quality Gate') } }
            steps { script { runQualityGate('Quality Gate') } }
        }
        stage('Security Scan') {
            when { beforeAgent true; expression { stageOn('Security Scan') } }
            steps { script { noContent('Security Scan') } }
        }
        stage('Package') {
            when { beforeAgent true; expression { stageOn('Package') } }
            steps { script { noContent('Package') } }
        }
        stage('Sign') {
            when { beforeAgent true; expression { stageOn('Sign') } }
            steps { script { noContent('Sign') } }
        }
        stage('Publish') {
            when { beforeAgent true; expression { stageOn('Publish') } }
            steps { script { runPublish('Publish') } }
        }
    }
    post {
        always {
            script { reportStageSwitches() }
        }
    }
}
